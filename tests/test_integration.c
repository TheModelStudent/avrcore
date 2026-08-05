/*
 * Whole programs driving real peripherals. The expected numbers here come off
 * the datasheet, worked out by hand, not from running the emulator and
 * writing down what it did.
 */
#include <string.h>

#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"
#include "harness.h"

static avr_t machine;

static uint64_t tx_cycle[8];
static unsigned tx_count;

static void on_tx(void *ctx, uint8_t byte)
{
    (void)byte;
    if (tx_count < 8u) {
        tx_cycle[tx_count++] = ((const avr_t *)ctx)->cycles;
    }
}

static unsigned toggle_count;
static uint8_t  last_portb;

static void on_port(void *ctx, avr_port_id_t port, uint8_t value, uint8_t ddr)
{
    (void)ctx;
    (void)ddr;
    if (port == AVR_PORT_B && value != last_portb) {
        toggle_count++;
        last_portb = value;
    }
}

static uint16_t ldi(uint8_t d, uint8_t k)
{
    return (uint16_t)(0xE000u | (uint16_t)(((k >> 4) & 0x0Fu) << 8) |
                      (uint16_t)(((d - 16u) & 0x0Fu) << 4) | (k & 0x0Fu));
}

static uint16_t out_io(uint8_t a, uint8_t r)
{
    return (uint16_t)(0xB800u | (uint16_t)(((a >> 4) & 0x03u) << 9) |
                      (uint16_t)((r & 0x1Fu) << 4) | (a & 0x0Fu));
}

static uint16_t in_io(uint8_t d, uint8_t a)
{
    return (uint16_t)(0xB000u | (uint16_t)(((a >> 4) & 0x03u) << 9) |
                      (uint16_t)((d & 0x1Fu) << 4) | (a & 0x0Fu));
}

/*
 * A byte written to UDR0 must appear on the wire one full frame time later.
 * 7810D 20.3.1: baud = f_osc / (16 * (UBRR + 1)), and an 8N1 frame is 10
 * bits, so at UBRR=103 and 16 MHz that is 16 * 104 * 10 = 16640 cycles.
 */
static void test_usart_frame_timing(void)
{
    uint16_t prog[32];
    size_t   n = 0u;
    const uint32_t expected = 16u * 104u * 10u;

    prog[n++] = ldi(16, 0u);
    prog[n++] = 0x9300u | (16u << 4); prog[n++] = AVR_REG_UBRR0H; /* sts */
    prog[n++] = ldi(16, 103u);
    prog[n++] = 0x9300u | (16u << 4); prog[n++] = AVR_REG_UBRR0L;
    prog[n++] = ldi(16, 0x08u);                                   /* TXEN0 */
    prog[n++] = 0x9300u | (16u << 4); prog[n++] = AVR_REG_UCSR0B;
    prog[n++] = ldi(16, 0x06u);                                   /* 8N1 */
    prog[n++] = 0x9300u | (16u << 4); prog[n++] = AVR_REG_UCSR0C;
    prog[n++] = ldi(17, 'A');
    prog[n++] = 0x9300u | (17u << 4); prog[n++] = AVR_REG_UDR0;
    const size_t write_at = n;
    prog[n++] = 0xCFFFu; /* rjmp .-2 */

    load_words(&machine, prog, n);
    tx_count = 0u;
    avr_usart_on_tx(&machine, on_tx, &machine);

    /* Run up to the store to UDR0 so we know the cycle it happened on. */
    while (machine.pc < write_at) {
        CHECK_EQ(avr_step(&machine, NULL), AVR_OK);
    }
    {
        const uint64_t at_write = machine.cycles;

        CHECK_EQ(avr_run_cycles(&machine, expected * 2u), AVR_OK);
        CHECK_EQ(tx_count, 1u);

        /* The frame starts on the tick after the write, so allow a couple of
         * cycles of slack for the store itself and the rjmp granularity. */
        {
            const uint64_t elapsed = tx_cycle[0] - at_write;
            CHECK(elapsed >= expected);
            CHECK(elapsed <= expected + 4u);
        }
    }
}

/* Timer0 at clk/1024 overflows every 256 * 1024 cycles (7810D 15.9.2). */
static void test_timer0_blink_rate(void)
{
    uint16_t prog[16];
    size_t   n = 0u;
    const uint32_t period = 256u * 1024u;
    const uint32_t seconds_worth = 16000000u;

    prog[n++] = ldi(16, 0x20u);
    prog[n++] = out_io(0x04u, 16u);  /* DDRB: PB5 output */
    prog[n++] = ldi(16, 0x05u);
    prog[n++] = out_io(0x25u, 16u);  /* TCCR0B: clk/1024 */
    const uint16_t spin = (uint16_t)n;
    prog[n++] = in_io(17u, 0x15u);   /* TIFR0 */
    prog[n++] = 0xFF10u;             /* sbrs r17, 0 (TOV0) */
    prog[n] = (uint16_t)(0xC000u | ((uint16_t)(spin - (n + 1u)) & 0x0FFFu));
    n++;
    prog[n++] = ldi(16, 0x01u);
    prog[n++] = out_io(0x15u, 16u);  /* write one to clear TOV0 */
    prog[n++] = ldi(16, 0x20u);
    prog[n++] = out_io(0x03u, 16u);  /* writing PINB toggles PORTB (14.2.2) */
    prog[n] = (uint16_t)(0xC000u | ((uint16_t)(spin - (n + 1u)) & 0x0FFFu));
    n++;

    load_words(&machine, prog, n);
    toggle_count = 0u;
    last_portb   = 0u;
    avr_gpio_on_write(&machine, on_port, NULL);

    CHECK_EQ(avr_run_cycles(&machine, seconds_worth), AVR_OK);

    /* One toggle per overflow, about 61 in a simulated second. Allow one
     * either side for where the run boundary lands. */
    {
        const unsigned expected = (unsigned)(seconds_worth / period);
        CHECK(toggle_count >= expected - 1u);
        CHECK(toggle_count <= expected + 1u);
    }
    CHECK_EQ(machine.warnings.illegal_opcode, 0u);
}

/*
 * A timer interrupt, end to end: vector table, dispatch, handler, RETI. The
 * handler counts overflows into SRAM so the test can check it actually ran.
 */
static void test_timer_interrupt_round_trip(void)
{
    uint16_t prog[64];
    size_t   n;

    memset(prog, 0, sizeof(prog));

    /* Vector 0: rjmp to main at word 0x30, so k = 0x30 - 1. Timer0 overflow
     * is vector 16, at word 0x20. */
    prog[0] = 0xC000u | 0x2Fu;

    n = 0x20u;
    prog[n++] = 0xC000u | 0x0Du; /* rjmp to the handler at word 0x2E */

    /* Handler at word 0x2E: increment the counter in r20, reti. */
    n = 0x2Eu;
    prog[n++] = 0x9543u;         /* inc r20 */
    prog[n++] = 0x9518u;         /* reti */

    /* main at word 0x30 */
    n = 0x30u;
    prog[n++] = ldi(16, 0x01u);
    prog[n++] = 0x9300u | (16u << 4); prog[n++] = AVR_REG_TIMSK0; /* TOIE0 */
    prog[n++] = ldi(16, 0x01u);
    prog[n++] = out_io(0x25u, 16u); /* TCCR0B: clk/1 */
    prog[n++] = 0x9478u;            /* sei */
    prog[n++] = 0xCFFFu;            /* rjmp .-2 */

    load_words(&machine, prog, 0x40u);
    CHECK_EQ(avr_run_cycles(&machine, 256u * 10u), AVR_OK);

    /* Ten overflows at clk/1 with a 256-tick period. The handler is short
     * enough that none are missed. */
    CHECK(machine.r[20] >= 8u);
    CHECK(machine.r[20] <= 11u);
    CHECK_EQ(machine.warnings.illegal_opcode, 0u);
    CHECK(!machine.halted);
}

/* A push/pop pair around a call must leave the stack exactly as it was. */
static void test_stack_balance_across_calls(void)
{
    uint16_t prog[16];
    size_t   n = 0u;

    prog[n++] = ldi(16, 0x11u);
    prog[n++] = 0x930Fu;         /* push r16 */
    prog[n++] = 0xD002u;         /* rcall +2 -> word 5 */
    prog[n++] = 0x911Fu;         /* pop r17 */
    prog[n++] = 0xCFFFu;         /* rjmp .-2 */
    prog[n++] = 0x9508u;         /* ret */

    load_words(&machine, prog, n);
    /* ldi, push, rcall, ret, pop */
    for (int i = 0; i < 5; i++) {
        CHECK_EQ(avr_step(&machine, NULL), AVR_OK);
    }
    CHECK_EQ(machine.r[17], 0x11u);
    CHECK_EQ(machine.sp, AVR_RAMEND);
    CHECK_EQ(machine.warnings.stack_overflow, 0u);
}

int main(void)
{
    test_usart_frame_timing();
    test_timer0_blink_rate();
    test_timer_interrupt_round_trip();
    test_stack_balance_across_calls();
    TEST_MAIN_END();
}
