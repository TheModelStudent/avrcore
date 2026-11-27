/*
 * avrcore-node: an ATmega328P board with an MCP2515 CAN controller and four
 * thermistors, paced to real time and wired to a SocketCAN interface.
 *
 *   avrcore-node --hex build/csn.hex --can vcan0 --udp 47011 [--freq 16000000]
 *
 * The wiring, as on the board:
 *
 *   SPI (PB3-PB5) and chip select PB2  -> MCP2515
 *   MCP2515 INT                        -> PD2, active low
 *   MCP2515 CAN side                   -> the SocketCAN interface
 *   ADC0-ADC3                          -> four 10 kOhm NTCs (B 3950) under 10 kOhm
 *   USART0 TX                          -> stdout, each line prefixed "[csn] "
 *
 * The temperatures come over UDP on 127.0.0.1 from whatever plays the physics:
 *
 *   T <t1> <t2> <t3> <t4>       the four temperatures in degC
 *   F <n> open|short|ok         force sensor n (1-4) open (1023 counts),
 *                               shorted (0 counts), or back to its temperature
 *
 * Until the first T datagram every sensor reads 25 degC, so a node started
 * before the physics is not a broken node.
 *
 * Pacing: every millisecond of wall clock runs one millisecond of CPU cycles,
 * then the sockets are polled. If the host falls more than 50 ms behind, the
 * lost time is dropped (not caught up in a burst, which no real node does) and
 * counted as a "late" event; the count is printed every 10 s.
 *
 * Linux only: SocketCAN and clock_nanosleep.
 */
#define _DEFAULT_SOURCE

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <net/if.h>
#include <netinet/in.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <linux/can.h>
#include <linux/can/raw.h>

#include "avrcore/avr.h"
#include "avrcore/peripherals.h"
#include "ihex.h"
#include "mcp2515.h"

#define CELLS          4u
#define CS_PIN         2u           /* PB2 */
#define INT_PIN        2u           /* PD2 */
#define DEFAULT_TEMP_C 25.0
#define MAX_LAG_NS     50000000LL   /* 50 ms */
#define REPORT_EVERY_MS 10000u
#define NS_PER_MS      1000000L

typedef enum { SENSOR_OK = 0, SENSOR_OPEN, SENSOR_SHORT } sensor_state_t;

/* ~36 KB: in .bss, not on the stack. */
static avr_t     machine;
static mcp2515_t controller;

static int    can_fd = -1;
static int    udp_fd = -1;
static double temp_c[CELLS] = { DEFAULT_TEMP_C, DEFAULT_TEMP_C, DEFAULT_TEMP_C, DEFAULT_TEMP_C };
static sensor_state_t sensor[CELLS];
static bool   cs_low;
static char   line[256];
static size_t line_len;

static unsigned long late_events;
static long long     worst_lag_ns; /* furthest behind the wall clock, late or not */
static unsigned long can_tx_errors;
static volatile sig_atomic_t stop_requested;

/* ---------------------------------------------------------------- board */

static void update_int_pin(void)
{
    avr_gpio_drive_pin(&machine, AVR_PORT_D, INT_PIN, !mcp2515_int_low(&controller), true);
}

static uint8_t on_spi(void *ctx, uint8_t mosi)
{
    const uint8_t miso = mcp2515_spi(&controller, mosi);
    (void)ctx;
    update_int_pin();
    return miso;
}

/* Chip select is low only while PB2 is an output driving low; an input floats
 * high on the board's pull-up. */
static void on_port_write(void *ctx, avr_port_id_t port, uint8_t value, uint8_t ddr)
{
    const uint8_t bit = (uint8_t)(1u << CS_PIN);
    bool now_low;

    (void)ctx;
    if (port != AVR_PORT_B) {
        return;
    }
    now_low = ((ddr & bit) != 0u) && ((value & bit) == 0u);
    if (now_low != cs_low) {
        cs_low = now_low;
        mcp2515_select(&controller, now_low);
        update_int_pin();
    }
}

/* 10 kOhm NTC (B 3950 K, 10 kOhm at 25 degC) to ground under 10 kOhm to the
 * reference. tools/ntc_table.py in btms-ecu inverts exactly this. */
static uint16_t ntc_counts(double celsius)
{
    const double kelvin = celsius + 273.15;
    const double r      = 10000.0 * exp(3950.0 * (1.0 / kelvin - 1.0 / 298.15));
    const double counts = floor(1023.0 * r / (10000.0 + r) + 0.5);
    if (!(counts >= 0.0)) {
        return 0u;
    }
    return (counts > 1023.0) ? 1023u : (uint16_t)counts;
}

static uint16_t on_adc(void *ctx, uint8_t channel)
{
    (void)ctx;
    if (channel >= CELLS) {
        return 0u;
    }
    switch (sensor[channel]) {
    case SENSOR_OPEN:  return 1023u;
    case SENSOR_SHORT: return 0u;
    default:           return ntc_counts(temp_c[channel]);
    }
}

static void on_usart(void *ctx, uint8_t byte)
{
    (void)ctx;
    if (byte == '\n' || line_len == sizeof(line) - 1u) {
        line[line_len] = '\0';
        (void)printf("[csn] %s\n", line);
        (void)fflush(stdout);
        line_len = 0u;
        if (byte == '\n') {
            return;
        }
    }
    if (byte != '\r') {
        line[line_len++] = (char)byte;
    }
}

/* --------------------------------------------------------------- CAN bus */

static void on_can_tx(void *ctx, uint32_t id, bool ext, uint8_t dlc, const uint8_t *data)
{
    struct can_frame f;

    (void)ctx;
    memset(&f, 0, sizeof(f));
    f.can_id  = ext ? (id & CAN_EFF_MASK) | CAN_EFF_FLAG : (id & CAN_SFF_MASK);
    f.can_dlc = dlc;
    memcpy(f.data, data, dlc);
    if (write(can_fd, &f, sizeof(f)) != (ssize_t)sizeof(f)) {
        can_tx_errors++;
    }
}

static int open_can(const char *ifname)
{
    struct sockaddr_can addr;
    struct ifreq        ifr;
    const int           fd = socket(PF_CAN, SOCK_RAW, CAN_RAW);

    if (fd < 0) {
        return -1;
    }
    memset(&ifr, 0, sizeof(ifr));
    (void)snprintf(ifr.ifr_name, sizeof(ifr.ifr_name), "%s", ifname);
    if (ioctl(fd, SIOCGIFINDEX, &ifr) < 0) {
        (void)close(fd);
        return -1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.can_family  = AF_CAN;
    addr.can_ifindex = ifr.ifr_ifindex;
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
        (void)close(fd);
        return -1;
    }
    return fd;
}

static void poll_can(void)
{
    struct can_frame f;

    while (read(can_fd, &f, sizeof(f)) == (ssize_t)sizeof(f)) {
        if ((f.can_id & (CAN_ERR_FLAG | CAN_RTR_FLAG)) != 0u) {
            continue;
        }
        if ((f.can_id & CAN_EFF_FLAG) != 0u) {
            (void)mcp2515_receive(&controller, f.can_id & CAN_EFF_MASK, true, f.can_dlc, f.data);
        } else {
            (void)mcp2515_receive(&controller, f.can_id & CAN_SFF_MASK, false, f.can_dlc, f.data);
        }
        update_int_pin();
    }
}

/* ------------------------------------------------------------ UDP control */

static int open_udp(unsigned port)
{
    struct sockaddr_in addr;
    const int          fd = socket(AF_INET, SOCK_DGRAM, 0);

    if (fd < 0) {
        return -1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_port        = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 ||
        fcntl(fd, F_SETFL, O_NONBLOCK) < 0) {
        (void)close(fd);
        return -1;
    }
    return fd;
}

static void handle_datagram(char *text)
{
    double t[CELLS];
    unsigned n;
    char state[16];

    if (sscanf(text, "T %lf %lf %lf %lf", &t[0], &t[1], &t[2], &t[3]) == 4) {
        for (unsigned i = 0u; i < CELLS; i++) {
            if (isfinite(t[i])) {
                temp_c[i] = t[i];
            }
        }
        return;
    }
    if (sscanf(text, "F %u %15s", &n, state) == 2 && n >= 1u && n <= CELLS) {
        if (strcmp(state, "open") == 0) {
            sensor[n - 1u] = SENSOR_OPEN;
        } else if (strcmp(state, "short") == 0) {
            sensor[n - 1u] = SENSOR_SHORT;
        } else if (strcmp(state, "ok") == 0) {
            sensor[n - 1u] = SENSOR_OK;
        } else {
            (void)fprintf(stderr, "avrcore-node: unknown sensor state '%s'\n", state);
        }
        return;
    }
    (void)fprintf(stderr, "avrcore-node: ignored datagram '%s'\n", text);
}

static void poll_udp(void)
{
    char    buf[128];
    ssize_t n;

    while ((n = recv(udp_fd, buf, sizeof(buf) - 1u, 0)) > 0) {
        buf[n] = '\0';
        handle_datagram(buf);
    }
}

/* ----------------------------------------------------------------- pacing */

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

static void add_ns(struct timespec *t, long ns)
{
    t->tv_nsec += ns;
    while (t->tv_nsec >= 1000000000L) {
        t->tv_nsec -= 1000000000L;
        t->tv_sec++;
    }
}

static long long diff_ns(const struct timespec *a, const struct timespec *b)
{
    return (long long)(a->tv_sec - b->tv_sec) * 1000000000LL + (long long)(a->tv_nsec - b->tv_nsec);
}

static void report(unsigned long seconds)
{
    (void)printf("avrcore-node: %lus, late %lu (most behind %.1f ms), can sent %lu, "
                 "received %lu, dropped by the controller %lu, send errors %lu\n",
                 seconds, late_events, (double)worst_lag_ns / 1e6,
                 (unsigned long)controller.frames_sent,
                 (unsigned long)controller.frames_received,
                 (unsigned long)controller.frames_lost, can_tx_errors);
    (void)fflush(stdout);
}

static void usage(void)
{
    (void)fprintf(stderr,
        "usage: avrcore-node --hex <image.hex> [--can vcan0] [--udp 47011] [--freq 16000000]\n");
}

int main(int argc, char **argv)
{
    const char     *hex  = NULL;
    const char     *bus  = "vcan0";
    unsigned        port = 47011u;
    uint32_t        freq = 16000000u;
    ihex_status_t   status;
    avr_result_t    res;
    struct timespec next, now;
    uint64_t        target;
    unsigned long   ms = 0u;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--hex") == 0 && i + 1 < argc) {
            hex = argv[++i];
        } else if (strcmp(argv[i], "--can") == 0 && i + 1 < argc) {
            bus = argv[++i];
        } else if (strcmp(argv[i], "--udp") == 0 && i + 1 < argc) {
            port = (unsigned)strtoul(argv[++i], NULL, 10);
        } else if (strcmp(argv[i], "--freq") == 0 && i + 1 < argc) {
            freq = (uint32_t)strtoul(argv[++i], NULL, 10);
        } else {
            usage();
            return 2;
        }
    }
    if (hex == NULL || port == 0u || port > 65535u || freq < 1000u) {
        usage();
        return 2;
    }

    (void)avr_init(&machine);
    machine.f_cpu = freq;
    res = ihex_load_file(&machine, hex, &status);
    if (res != AVR_OK) {
        (void)fprintf(stderr, "avrcore-node: %s: %s\n", hex,
                      status.reason != NULL ? status.reason : avr_result_str(res));
        return 1;
    }
    can_fd = open_can(bus);
    if (can_fd < 0) {
        (void)fprintf(stderr, "avrcore-node: cannot open CAN interface %s: %s\n", bus, strerror(errno));
        return 1;
    }
    udp_fd = open_udp(port);
    if (udp_fd < 0) {
        (void)fprintf(stderr, "avrcore-node: cannot bind UDP 127.0.0.1:%u: %s\n", port, strerror(errno));
        return 1;
    }

    mcp2515_init(&controller, on_can_tx, NULL);
    avr_spi_on_transfer(&machine, on_spi, NULL);
    avr_gpio_on_write(&machine, on_port_write, NULL);
    avr_adc_on_sample(&machine, on_adc, NULL);
    avr_usart_on_tx(&machine, on_usart, NULL);
    update_int_pin();

    (void)signal(SIGINT, on_signal);
    (void)signal(SIGTERM, on_signal);
    (void)printf("avrcore-node: %s at %u Hz, CAN %s, UDP 127.0.0.1:%u\n", hex, freq, bus, port);
    (void)fflush(stdout);

    (void)clock_gettime(CLOCK_MONOTONIC, &next);
    target = 0u;
    while (!stop_requested) {
        target += freq / 1000u;
        if (machine.cycles < target) {
            res = avr_run_cycles(&machine, target - machine.cycles);
            if (res != AVR_OK) {
                (void)fprintf(stderr, "avrcore-node: CPU stopped at pc=0x%04x: %s\n",
                              (unsigned)machine.pc * 2u, avr_result_str(res));
                return 1;
            }
        }
        poll_udp();
        poll_can();

        ms++;
        if (ms % REPORT_EVERY_MS == 0u) {
            report(ms / 1000u);
        }

        add_ns(&next, NS_PER_MS);
        (void)clock_gettime(CLOCK_MONOTONIC, &now);
        if (diff_ns(&now, &next) > worst_lag_ns) {
            worst_lag_ns = diff_ns(&now, &next);
        }
        if (diff_ns(&now, &next) > MAX_LAG_NS) {
            late_events++;
            next = now; /* the lost time is lost */
        }
        while (clock_nanosleep(CLOCK_MONOTONIC, TIMER_ABSTIME, &next, NULL) == EINTR &&
               !stop_requested) {
        }
    }
    report(ms / 1000u);
    return 0;
}
