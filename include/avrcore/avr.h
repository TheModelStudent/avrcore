/*
 * avrcore - an ATmega328P emulator.
 *
 * Section numbers in comments refer to the ATmega328P datasheet, Atmel doc
 * 7810D. Everything under src/core/ sticks to C99, allocates nothing, and
 * does no I/O of its own.
 */
#ifndef AVRCORE_AVR_H
#define AVRCORE_AVR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 8.2-8.4. The PC counts words, not bytes, so flash is an array of words. */
#define AVR_FLASH_WORDS  16384u
#define AVR_FLASH_BYTES  (AVR_FLASH_WORDS * 2u)
#define AVR_SRAM_BYTES   2048u
#define AVR_EEPROM_BYTES 1024u

/* Data space is flat, and the low addresses alias other things (8.3):
 *
 *   0x0000-0x001F  R0-R31
 *   0x0020-0x005F  the 64 I/O registers IN and OUT can reach
 *   0x0060-0x00FF  extended I/O, LDS/STS only
 *   0x0100-0x08FF  SRAM
 */
#define AVR_NUM_REGS   32u
#define AVR_IO_BASE    0x0020u
#define AVR_IO_BYTES   224u
#define AVR_SRAM_BASE  0x0100u
#define AVR_RAMEND     0x08FFu

#define AVR_IO_TO_DATA(io_addr)   ((uint16_t)((io_addr) + AVR_IO_BASE))
#define AVR_DATA_TO_IO(data_addr) ((uint8_t)((data_addr) - AVR_IO_BASE))

/* 7.3.1 */
typedef enum {
    AVR_SREG_C = 0,
    AVR_SREG_Z,
    AVR_SREG_N,
    AVR_SREG_V,
    AVR_SREG_S,
    AVR_SREG_H,
    AVR_SREG_T,
    AVR_SREG_I
} avr_sreg_bit_t;

typedef enum {
    AVR_OK = 0,
    AVR_ERR_NULL_ARG,
    AVR_ERR_BAD_REGISTER,
    AVR_ERR_BAD_ADDRESS,
    AVR_ERR_BAD_SIZE,
    AVR_ERR_ILLEGAL_OPCODE,
    AVR_ERR_HALTED
} avr_result_t;

const char *avr_result_str(avr_result_t result);

/* Things firmware is allowed to do but probably didn't mean to. The core has
 * no way to print a complaint, so it counts them and lets the host decide. */
typedef struct {
    uint32_t oob_reads;
    uint32_t oob_writes;
    uint32_t stack_overflow;
    uint32_t unsupported;
    uint32_t pc_wrapped;
    uint32_t illegal_opcode;
} avr_warnings_t;

/* One 8-bit port (14). drive/drive_mask are the host's, not the chip's:
 * they're how a test bench or front end pulls an input pin around. */
typedef struct {
    uint8_t port;
    uint8_t ddr;
    uint8_t drive;
    uint8_t drive_mask;
} avr_port_t;

typedef enum {
    AVR_PORT_B = 0,
    AVR_PORT_C,
    AVR_PORT_D,
    AVR_PORT_COUNT
} avr_port_id_t;

/* Timer0, 8-bit (15) */
typedef struct {
    uint8_t tcnt;
    uint8_t ocra;
    uint8_t ocrb;
    uint8_t ocra_buf;   /* PWM writes land here first, commit at TOP/BOTTOM */
    uint8_t ocrb_buf;
    uint8_t tccra;
    uint8_t tccrb;
    bool    counting_up;
} avr_timer0_t;

/* Timer1, 16-bit (16) */
typedef struct {
    uint16_t tcnt;
    uint16_t ocra;
    uint16_t ocrb;
    uint16_t icr;
    uint16_t ocra_buf;
    uint16_t ocrb_buf;
    uint8_t  tccra;
    uint8_t  tccrb;
    uint8_t  tccrc;
    /* All four 16-bit registers share this one byte (16.3). It's the reason
     * interleaving two 16-bit accesses corrupts both. */
    uint8_t  temp;
    bool     counting_up;
} avr_timer1_t;

/* USART0 (20) */
typedef struct {
    uint8_t  rx_fifo[2];
    uint8_t  rx_count;
    uint8_t  tx_buffer;
    bool     tx_buffer_full;
    bool     tx_shifting;
    uint32_t tx_countdown;
    uint8_t  tx_shift_byte;
    bool     rx_shifting;
    uint32_t rx_countdown;
    uint8_t  rx_shift_byte;
} avr_usart_t;

/* EEPROM controller (8.6) */
typedef struct {
    uint32_t write_countdown;
    uint8_t  eempe_countdown;
} avr_eeprom_t;

/* SPI master (19). SPCR, SPSR and SPDR themselves live in io[] like every
 * other register, because the interrupt table reads SPIF and SPIE from there;
 * this is only what the registers can't show. */
typedef struct {
    bool     busy;        /* a byte is being shifted */
    uint32_t countdown;   /* CPU cycles until it's done */
    uint8_t  tx;          /* the byte going out */
    bool     spif_seen;   /* SPSR was read with SPIF set: half of the clear (19.5.2) */
} avr_spi_t;

/* ADC (24). Same split: the registers are in io[]. */
typedef struct {
    bool     converting;
    uint32_t countdown;
    bool     first;       /* the next conversion is the first since ADEN went up */
    bool     locked;      /* ADCL was read and ADCH not yet (24.9.3) */
} avr_adc_t;

typedef void (*avr_usart_tx_fn)(void *ctx, uint8_t byte);
typedef void (*avr_port_write_fn)(void *ctx, avr_port_id_t port, uint8_t value, uint8_t ddr);
/* One byte both ways: what the master shifted out, and what comes back on MISO. */
typedef uint8_t (*avr_spi_xfer_fn)(void *ctx, uint8_t mosi);
/* The pin voltage on `channel` (0-7, or 8 for the temperature sensor) as a
 * 10-bit conversion result, 0..1023. */
typedef uint16_t (*avr_adc_sample_fn)(void *ctx, uint8_t channel);

/*
 * The whole machine. It's a plain struct because the core never allocates,
 * so the caller has to be able to declare one. Use the functions below rather
 * than reaching into it; the layout isn't a promise.
 *
 * SREG and SP live here as fields even though hardware maps them at 0x5F and
 * 0x5D/0x5E. Almost every instruction touches them, and keeping two copies in
 * sync is a bug waiting to happen, so avr_mem_read8/write8 special-case those
 * addresses instead.
 *
 * Watch out: this is ~36 KB, mostly flash. Fine as a global or static, but it
 * will blow a default thread stack if you declare one as a local.
 */
typedef struct avr_s {
    uint8_t  r[AVR_NUM_REGS];
    uint8_t  sreg;
    uint16_t sp;
    uint16_t pc;              /* word address */

    uint16_t flash[AVR_FLASH_WORDS];
    uint8_t  sram[AVR_SRAM_BYTES];
    uint8_t  eeprom[AVR_EEPROM_BYTES];
    uint8_t  io[AVR_IO_BYTES];

    uint32_t     prescaler;   /* both timers tap this same counter (17) */
    avr_port_t   port[AVR_PORT_COUNT];
    avr_timer0_t timer0;
    avr_timer1_t timer1;
    avr_usart_t  usart0;
    avr_eeprom_t eeprom_ctl;
    avr_spi_t    spi;
    avr_adc_t    adc;

    /* Not a real register; the chip has no idea what crystal you soldered on.
     * The USART and EEPROM need it to turn a time into a cycle count. */
    uint32_t f_cpu;

    uint8_t stall_cycles;     /* EERE parks the CPU for four cycles (8.6.3) */

    avr_usart_tx_fn   usart_tx;
    void             *usart_tx_ctx;
    avr_port_write_fn port_write;
    void             *port_write_ctx;
    avr_spi_xfer_fn   spi_xfer;
    void             *spi_xfer_ctx;
    avr_adc_sample_fn adc_sample;
    void             *adc_sample_ctx;

    uint64_t cycles;

    bool halted;
    bool sleeping;
    bool break_hit;

    /* Set whenever SREG.I goes 0 -> 1. The next instruction then runs before
     * any interrupt can be taken. See irq.h. */
    bool irq_inhibit;

    avr_warnings_t warnings;
} avr_t;

/* Zero everything and come up as if power was just applied. */
avr_result_t avr_init(avr_t *avr);

/* Reset the core but leave flash, SRAM and EEPROM alone, like the real thing
 * (11.2). */
avr_result_t avr_reset(avr_t *avr);

/*
 * Copy a program into flash. Offsets are in BYTES because that's what an
 * Intel HEX record hands you, and both have to be even. Words are
 * little-endian, matching avr-objcopy. Call it as many times as you need for
 * a split image.
 */
avr_result_t avr_load_flash(avr_t *avr, uint32_t byte_addr, const uint8_t *data,
                            size_t len_bytes);

/* Run one instruction, plus any interrupt that fires first. */
avr_result_t avr_step(avr_t *avr, uint8_t *cycles_out);

/* Run until at least `cycles` have gone by. Overshoots by up to 4 rather than
 * stopping halfway through an instruction. */
avr_result_t avr_run_cycles(avr_t *avr, uint64_t cycles);

/*
 * The data address map, aliases and all. Reads take a non-const avr_t because
 * some I/O reads change state (reading UDR0 pops the receive FIFO).
 *
 * Past RAMEND, reads give 0xFF and writes vanish, both bumping a counter in
 * avr->warnings. No error return, because the hardware has no way to raise
 * one either.
 */
uint8_t avr_mem_read8(avr_t *avr, uint16_t addr);
void    avr_mem_write8(avr_t *avr, uint16_t addr, uint8_t value);

avr_result_t avr_read_reg(const avr_t *avr, uint8_t reg, uint8_t *out);
avr_result_t avr_write_reg(avr_t *avr, uint8_t reg, uint8_t value);

/* Inline because the interpreter hits these on nearly every instruction. The
 * casts to unsigned are load-bearing: uint8_t promotes to signed int first,
 * which makes the & below a sign conversion. */
static inline bool avr_sreg_get(const avr_t *avr, avr_sreg_bit_t bit)
{
    return (((unsigned int)avr->sreg >> (unsigned int)bit) & 1u) != 0u;
}

static inline void avr_sreg_set(avr_t *avr, avr_sreg_bit_t bit, bool value)
{
    const uint8_t mask = (uint8_t)(1u << (unsigned int)bit);
    avr->sreg = value ? (uint8_t)(avr->sreg | mask)
                      : (uint8_t)(avr->sreg & (uint8_t)~mask);
}

static inline bool avr_sreg_get_c(const avr_t *a) { return avr_sreg_get(a, AVR_SREG_C); }
static inline bool avr_sreg_get_z(const avr_t *a) { return avr_sreg_get(a, AVR_SREG_Z); }
static inline bool avr_sreg_get_n(const avr_t *a) { return avr_sreg_get(a, AVR_SREG_N); }
static inline bool avr_sreg_get_v(const avr_t *a) { return avr_sreg_get(a, AVR_SREG_V); }
static inline bool avr_sreg_get_s(const avr_t *a) { return avr_sreg_get(a, AVR_SREG_S); }
static inline bool avr_sreg_get_h(const avr_t *a) { return avr_sreg_get(a, AVR_SREG_H); }
static inline bool avr_sreg_get_t(const avr_t *a) { return avr_sreg_get(a, AVR_SREG_T); }
static inline bool avr_sreg_get_i(const avr_t *a) { return avr_sreg_get(a, AVR_SREG_I); }

static inline void avr_sreg_set_c(avr_t *a, bool v) { avr_sreg_set(a, AVR_SREG_C, v); }
static inline void avr_sreg_set_z(avr_t *a, bool v) { avr_sreg_set(a, AVR_SREG_Z, v); }
static inline void avr_sreg_set_n(avr_t *a, bool v) { avr_sreg_set(a, AVR_SREG_N, v); }
static inline void avr_sreg_set_v(avr_t *a, bool v) { avr_sreg_set(a, AVR_SREG_V, v); }
static inline void avr_sreg_set_s(avr_t *a, bool v) { avr_sreg_set(a, AVR_SREG_S, v); }
static inline void avr_sreg_set_h(avr_t *a, bool v) { avr_sreg_set(a, AVR_SREG_H, v); }
static inline void avr_sreg_set_t(avr_t *a, bool v) { avr_sreg_set(a, AVR_SREG_T, v); }
static inline void avr_sreg_set_i(avr_t *a, bool v) { avr_sreg_set(a, AVR_SREG_I, v); }

/* X, Y and Z are just fixed register pairs (7.4.1). These are register file
 * indices; the AVR_REG_* names in atmega328p.h are data addresses. */
#define AVR_R_XL 26u
#define AVR_R_XH 27u
#define AVR_R_YL 28u
#define AVR_R_YH 29u
#define AVR_R_ZL 30u
#define AVR_R_ZH 31u

static inline uint16_t avr_get_x(const avr_t *a)
{
    return (uint16_t)(((uint16_t)a->r[AVR_R_XH] << 8) | a->r[AVR_R_XL]);
}

static inline uint16_t avr_get_y(const avr_t *a)
{
    return (uint16_t)(((uint16_t)a->r[AVR_R_YH] << 8) | a->r[AVR_R_YL]);
}

static inline uint16_t avr_get_z(const avr_t *a)
{
    return (uint16_t)(((uint16_t)a->r[AVR_R_ZH] << 8) | a->r[AVR_R_ZL]);
}

static inline void avr_set_x(avr_t *a, uint16_t v)
{
    a->r[AVR_R_XL] = (uint8_t)(v & 0xFFu);
    a->r[AVR_R_XH] = (uint8_t)(v >> 8);
}

static inline void avr_set_y(avr_t *a, uint16_t v)
{
    a->r[AVR_R_YL] = (uint8_t)(v & 0xFFu);
    a->r[AVR_R_YH] = (uint8_t)(v >> 8);
}

static inline void avr_set_z(avr_t *a, uint16_t v)
{
    a->r[AVR_R_ZL] = (uint8_t)(v & 0xFFu);
    a->r[AVR_R_ZH] = (uint8_t)(v >> 8);
}

#ifdef __cplusplus
}
#endif

#endif
