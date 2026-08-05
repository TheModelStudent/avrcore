#include <string.h>

#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"
#include "harness.h"

static avr_t machine;

/*
 * Idle the part so the timers get real cycles to count. Flash is filled with
 * NOPs rather than a self-loop because rjmp costs 2 cycles, and
 * avr_run_cycles never stops mid-instruction -- a 2-cycle idle instruction
 * would overshoot the target and blur every edge these tests are checking.
 */
static void idle(uint64_t cycles)
{
    memset(machine.flash, 0, sizeof(machine.flash));
    (void)avr_run_cycles(&machine, cycles);
}

static void test_timer0_normal_overflow(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_TCCR0B, 0x01u); /* clk/1, normal mode */

    idle(255u);
    CHECK(!avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_OVF));

    idle(8u);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_OVF));
}

static void test_timer0_prescaler(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_TCCR0B, 0x03u); /* clk/64 */

    idle(63u);
    CHECK_EQ(machine.timer0.tcnt, 0u); /* not one full prescaler period yet */

    idle(64u);
    CHECK(machine.timer0.tcnt >= 1u);
    CHECK(machine.timer0.tcnt <= 2u);
}

/* CTC period is OCR0A + 1 ticks (7810D 15.7.2). */
static void test_timer0_ctc(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_TCCR0A, 0x02u); /* WGM01, CTC */
    avr_mem_write8(&machine, AVR_REG_OCR0A, 9u);
    avr_mem_write8(&machine, AVR_REG_TCCR0B, 0x01u); /* clk/1 */

    idle(9u);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_COMPA));
    CHECK(!avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_OVF)); /* TOP < MAX */

    idle(2u);
    CHECK(machine.timer0.tcnt <= 1u); /* wrapped back through 0 */
}

static void test_timer0_stopped_when_cs_zero(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_TCCR0B, 0x00u);
    idle(1000u);
    CHECK_EQ(machine.timer0.tcnt, 0u);
}

static void test_timer1_16bit_access_order(void)
{
    (void)avr_init(&machine);

    /* 7810D 16.3: write high, then low; the low write commits both. */
    avr_mem_write8(&machine, AVR_REG_TCNT1H, 0x12u);
    CHECK_EQ(machine.timer1.tcnt, 0u); /* nothing committed yet */
    avr_mem_write8(&machine, AVR_REG_TCNT1L, 0x34u);
    CHECK_EQ(machine.timer1.tcnt, 0x1234u);

    /* Read low first: that latches high into TEMP. */
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_TCNT1L), 0x34u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_TCNT1H), 0x12u);
}

/* The shared TEMP byte is why interleaving two 16-bit accesses corrupts them.
 * Reproducing that is a feature, not a bug. */
static void test_timer1_temp_is_shared(void)
{
    (void)avr_init(&machine);

    avr_mem_write8(&machine, AVR_REG_OCR1AH, 0xAAu);
    avr_mem_write8(&machine, AVR_REG_ICR1H, 0xBBu);  /* clobbers TEMP */
    avr_mem_write8(&machine, AVR_REG_OCR1AL, 0x01u); /* picks up 0xBB, not 0xAA */

    CHECK_EQ(machine.timer1.ocra, 0xBB01u);
}

static void test_timer1_overflow(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_TCCR1B, 0x01u); /* clk/1, normal */
    avr_mem_write8(&machine, AVR_REG_TCNT1H, 0xFFu);
    avr_mem_write8(&machine, AVR_REG_TCNT1L, 0xF0u);

    idle(15u);
    CHECK(!avr_irq_is_flagged(&machine, AVR_IRQ_TIMER1_OVF));
    idle(8u);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER1_OVF));
}

static void test_timer1_input_capture(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_TCCR1B, 0x01u);
    idle(100u);

    avr_timer1_capture(&machine);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER1_CAPT));
    CHECK_EQ(machine.timer1.icr, machine.timer1.tcnt);
}

static void test_gpio_pullups_and_drive(void)
{
    (void)avr_init(&machine);

    /* Input with pull-up: PORT bit set, DDR clear, nothing driving. */
    avr_mem_write8(&machine, AVR_REG_DDRB, 0x00u);
    avr_mem_write8(&machine, AVR_REG_PORTB, 0x01u);
    CHECK(avr_gpio_read_pin(&machine, AVR_PORT_B, 0u));

    /* A host pulling it low wins over the pull-up. */
    avr_gpio_drive_pin(&machine, AVR_PORT_B, 0u, false, true);
    CHECK(!avr_gpio_read_pin(&machine, AVR_PORT_B, 0u));
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_PINB) & 1u, 0u);

    /* Releasing it hands the pin back to the pull-up. */
    avr_gpio_drive_pin(&machine, AVR_PORT_B, 0u, false, false);
    CHECK(avr_gpio_read_pin(&machine, AVR_PORT_B, 0u));

    /* An output pin ignores an external driver. */
    avr_mem_write8(&machine, AVR_REG_DDRB, 0x01u);
    avr_mem_write8(&machine, AVR_REG_PORTB, 0x01u);
    avr_gpio_drive_pin(&machine, AVR_PORT_B, 0u, false, true);
    CHECK(avr_gpio_read_pin(&machine, AVR_PORT_B, 0u));
}

/* 7810D 14.2.2: writing a ONE to PINxn toggles PORTxn. */
static void test_gpio_pin_toggle(void)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_DDRB, 0xFFu);
    avr_mem_write8(&machine, AVR_REG_PORTB, 0x0Fu);

    avr_mem_write8(&machine, AVR_REG_PINB, 0x03u);
    CHECK_EQ(machine.port[AVR_PORT_B].port, 0x0Cu);
}

static unsigned callback_hits;
static uint8_t  callback_port;

static void on_port_write(void *ctx, avr_port_id_t port, uint8_t value, uint8_t ddr)
{
    (void)ctx;
    (void)ddr;
    if (port == AVR_PORT_B) {
        callback_hits++;
        callback_port = value;
    }
}

static void test_gpio_callback(void)
{
    (void)avr_init(&machine);
    callback_hits = 0u;
    avr_gpio_on_write(&machine, on_port_write, NULL);

    avr_mem_write8(&machine, AVR_REG_PORTB, 0x81u);
    CHECK_EQ(callback_hits, 1u);
    CHECK_EQ(callback_port, 0x81u);

    avr_gpio_on_write(&machine, NULL, NULL);
    avr_mem_write8(&machine, AVR_REG_PORTB, 0x00u);
    CHECK_EQ(callback_hits, 1u); /* detached */
}

static uint8_t  tx_log[16];
static unsigned tx_count;

static void on_tx(void *ctx, uint8_t byte)
{
    (void)ctx;
    if (tx_count < sizeof(tx_log)) {
        tx_log[tx_count++] = byte;
    }
}

static void configure_usart_8n1(uint16_t ubrr)
{
    avr_mem_write8(&machine, AVR_REG_UBRR0H, (uint8_t)(ubrr >> 8));
    avr_mem_write8(&machine, AVR_REG_UBRR0L, (uint8_t)(ubrr & 0xFFu));
    avr_mem_write8(&machine, AVR_REG_UCSR0C, 0x06u); /* 8 data bits, no parity, 1 stop */
    avr_mem_write8(&machine, AVR_REG_UCSR0B, 0x18u); /* RXEN0 | TXEN0 */
}

static void test_usart_frame_geometry(void)
{
    (void)avr_init(&machine);
    configure_usart_8n1(103u); /* 9600 baud at 16 MHz */

    CHECK_EQ(avr_usart_frame_bits(&machine), 10u); /* 1 start + 8 data + 1 stop */
    CHECK_EQ(avr_usart_frame_cycles(&machine), 16u * 104u * 10u);

    /* U2X0 halves the cycles per bit. */
    avr_mem_write8(&machine, AVR_REG_UCSR0A,
                   (uint8_t)(avr_mem_read8(&machine, AVR_REG_UCSR0A) | 0x02u));
    CHECK_EQ(avr_usart_frame_cycles(&machine), 8u * 104u * 10u);

    /* 2 stop bits and even parity each add a bit. */
    avr_mem_write8(&machine, AVR_REG_UCSR0A, 0x20u);
    avr_mem_write8(&machine, AVR_REG_UCSR0C, 0x2Eu);
    CHECK_EQ(avr_usart_frame_bits(&machine), 12u);
}

static void test_usart_transmit(void)
{
    (void)avr_init(&machine);
    tx_count = 0u;
    avr_usart_on_tx(&machine, on_tx, NULL);
    configure_usart_8n1(0u); /* fastest: 16 cycles per bit, 160 per frame */

    CHECK(avr_mem_read8(&machine, AVR_REG_UCSR0A) & 0x20u); /* UDRE0 set at reset */

    avr_mem_write8(&machine, AVR_REG_UDR0, 'A');
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_UCSR0A) & 0x20u, 0u); /* UDRE0 cleared */

    idle(100u);
    CHECK_EQ(tx_count, 0u); /* still shifting */

    idle(200u);
    CHECK_EQ(tx_count, 1u);
    CHECK_EQ(tx_log[0], 'A');
    CHECK(avr_mem_read8(&machine, AVR_REG_UCSR0A) & 0x40u); /* TXC0 */
}

static void test_usart_receive(void)
{
    (void)avr_init(&machine);
    configure_usart_8n1(0u);

    CHECK(avr_usart_receive(&machine, 'Z'));
    CHECK(!avr_usart_receive(&machine, 'Y')); /* already shifting */

    idle(50u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_UCSR0A) & 0x80u, 0u); /* RXC0 not yet */

    idle(200u);
    CHECK(avr_mem_read8(&machine, AVR_REG_UCSR0A) & 0x80u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_UDR0), 'Z');
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_UCSR0A) & 0x80u, 0u); /* reading clears it */
}

static void test_usart_receiver_disabled(void)
{
    (void)avr_init(&machine);
    configure_usart_8n1(0u);
    avr_mem_write8(&machine, AVR_REG_UCSR0B, 0x08u); /* TXEN only */
    CHECK(!avr_usart_receive(&machine, 'Q'));
}

static void test_eeprom_write_takes_time(void)
{
    uint8_t value = 0u;

    (void)avr_init(&machine);
    machine.f_cpu = 16000000u;

    avr_mem_write8(&machine, AVR_REG_EEARH, 0x00u);
    avr_mem_write8(&machine, AVR_REG_EEARL, 0x10u);
    avr_mem_write8(&machine, AVR_REG_EEDR, 0x5Au);

    /* 7810D 8.6.3: EEMPE must be set first, then EEPE within four cycles. */
    avr_mem_write8(&machine, AVR_REG_EECR, 0x04u);
    avr_mem_write8(&machine, AVR_REG_EECR, 0x02u);

    CHECK(avr_mem_read8(&machine, AVR_REG_EECR) & 0x02u); /* EEPE still busy */
    CHECK_EQ(avr_eeprom_read(&machine, 0x10u, &value), AVR_OK);
    CHECK_EQ(value, 0x5Au); /* the array updates immediately; the flag is the timer */

    idle(1000u);
    CHECK(avr_mem_read8(&machine, AVR_REG_EECR) & 0x02u); /* 3.4 ms is far longer */

    idle(60000u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_EECR) & 0x02u, 0u);
}

static void test_eeprom_write_needs_eempe(void)
{
    uint8_t value = 0u;

    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_EEARL, 0x20u);
    avr_mem_write8(&machine, AVR_REG_EEDR, 0x99u);

    avr_mem_write8(&machine, AVR_REG_EECR, 0x02u); /* EEPE with no EEMPE: ignored */
    CHECK_EQ(avr_eeprom_read(&machine, 0x20u, &value), AVR_OK);
    CHECK_EQ(value, 0xFFu); /* still erased */
}

static void test_eeprom_read_stalls_cpu(void)
{
    (void)avr_init(&machine);
    CHECK_EQ(avr_eeprom_write(&machine, 0x30u, 0x77u), AVR_OK);

    avr_mem_write8(&machine, AVR_REG_EEARL, 0x30u);
    avr_mem_write8(&machine, AVR_REG_EECR, 0x01u); /* EERE */

    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_EEDR), 0x77u);
    CHECK_EQ(machine.stall_cycles, 4u); /* 7810D 8.6.3 */

    {
        uint8_t cycles = 0u;
        machine.flash[0] = 0x0000u;
        machine.pc = 0u;
        (void)avr_step(&machine, &cycles);
        CHECK_EQ(cycles, 4u); /* the stall is spent before the next instruction */
        CHECK_EQ(machine.stall_cycles, 0u);
    }
}

static void test_eeprom_bounds(void)
{
    uint8_t value = 0u;
    (void)avr_init(&machine);
    CHECK_EQ(avr_eeprom_read(&machine, AVR_EEPROM_BYTES, &value), AVR_ERR_BAD_ADDRESS);
    CHECK_EQ(avr_eeprom_write(&machine, AVR_EEPROM_BYTES, 0u), AVR_ERR_BAD_ADDRESS);
    CHECK_EQ(avr_eeprom_read(NULL, 0u, &value), AVR_ERR_NULL_ARG);
}

int main(void)
{
    test_timer0_normal_overflow();
    test_timer0_prescaler();
    test_timer0_ctc();
    test_timer0_stopped_when_cs_zero();
    test_timer1_16bit_access_order();
    test_timer1_temp_is_shared();
    test_timer1_overflow();
    test_timer1_input_capture();
    test_gpio_pullups_and_drive();
    test_gpio_pin_toggle();
    test_gpio_callback();
    test_usart_frame_geometry();
    test_usart_transmit();
    test_usart_receive();
    test_usart_receiver_disabled();
    test_eeprom_write_takes_time();
    test_eeprom_write_needs_eempe();
    test_eeprom_read_stalls_cpu();
    test_eeprom_bounds();
    TEST_MAIN_END();
}
