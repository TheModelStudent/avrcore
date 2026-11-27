#include <string.h>

#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "avrcore/peripherals.h"
#include "harness.h"

static avr_t machine;

/* NOPs, so every step is one cycle and the edges land exactly (see
 * test_peripherals.c). */
static void idle(uint64_t cycles)
{
    memset(machine.flash, 0, sizeof(machine.flash));
    (void)avr_run_cycles(&machine, cycles);
}

/* A device that answers each byte with its complement and remembers what it
 * was sent. */
typedef struct {
    uint8_t  got[16];
    unsigned count;
} probe_t;

static uint8_t probe_xfer(void *ctx, uint8_t mosi)
{
    probe_t *p = (probe_t *)ctx;
    if (p->count < sizeof(p->got)) {
        p->got[p->count] = mosi;
    }
    p->count++;
    return (uint8_t)~mosi;
}

static bool spif(void)
{
    return avr_irq_is_flagged(&machine, AVR_IRQ_SPI_STC);
}

static void master(uint8_t spcr_extra)
{
    (void)avr_init(&machine);
    avr_mem_write8(&machine, AVR_REG_SPCR,
                   (uint8_t)((1u << AVR_SPCR_SPE) | (1u << AVR_SPCR_MSTR) | spcr_extra));
}

/* SPR0 is f/16, so a byte is 8 * 16 = 128 cycles (Table 19-5). */
static void test_byte_at_spr0_takes_128_cycles(void)
{
    probe_t probe = { { 0u }, 0u };

    master(1u << AVR_SPCR_SPR0);
    avr_spi_on_transfer(&machine, probe_xfer, &probe);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x5Au);

    idle(127u);
    CHECK(!spif());
    CHECK_EQ(probe.count, 0u);

    idle(1u);
    CHECK(spif());
    CHECK_EQ(probe.count, 1u);
    CHECK_EQ(probe.got[0], 0x5Au);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SPDR), 0xA5u); /* the device's answer */
}

static void test_every_divider(void)
{
    /* SPR1:0 -> 4, 16, 64, 128; SPI2X halves each. */
    static const uint32_t expect[2][4] = { { 32u, 128u, 512u, 1024u },
                                           { 16u, 64u, 256u, 512u } };

    for (unsigned x2 = 0u; x2 < 2u; x2++) {
        for (unsigned spr = 0u; spr < 4u; spr++) {
            master((uint8_t)spr);
            avr_mem_write8(&machine, AVR_REG_SPSR, (uint8_t)x2);
            avr_mem_write8(&machine, AVR_REG_SPDR, 0x00u);
            idle(expect[x2][spr] - 1u);
            CHECK(!spif());
            idle(1u);
            CHECK(spif());
        }
    }
}

static void test_nothing_without_a_device(void)
{
    master(0u);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x12u);
    idle(32u);
    CHECK(spif());
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SPDR), 0xFFu); /* MISO floats high */
}

static void test_no_transfer_unless_enabled_master(void)
{
    probe_t probe = { { 0u }, 0u };

    (void)avr_init(&machine);
    avr_spi_on_transfer(&machine, probe_xfer, &probe);

    avr_mem_write8(&machine, AVR_REG_SPCR, 1u << AVR_SPCR_MSTR); /* SPE off */
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x01u);
    idle(100u);
    CHECK(!spif());

    avr_mem_write8(&machine, AVR_REG_SPCR, 1u << AVR_SPCR_SPE); /* slave */
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x02u);
    idle(100u);
    CHECK(!spif());
    CHECK_EQ(probe.count, 0u);
}

/* 19.5.2: read SPSR with SPIF set, then access SPDR. */
static void test_spif_cleared_by_the_read_sequence(void)
{
    uint8_t spsr;

    master(0u);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x00u);
    idle(32u);
    CHECK(spif());

    (void)avr_mem_read8(&machine, AVR_REG_SPDR); /* SPDR alone does nothing */
    CHECK(spif());

    spsr = avr_mem_read8(&machine, AVR_REG_SPSR);
    CHECK((spsr & (1u << AVR_SPSR_SPIF)) != 0u);
    CHECK(spif()); /* SPSR alone does nothing either */

    (void)avr_mem_read8(&machine, AVR_REG_SPDR);
    CHECK(!spif());
}

static void test_spdr_write_also_completes_the_sequence(void)
{
    master(0u);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x00u);
    idle(32u);
    (void)avr_mem_read8(&machine, AVR_REG_SPSR);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x01u); /* the usual polled loop */
    CHECK(!spif());
    CHECK(machine.spi.busy);
}

/* An SPSR read from before this SPIF existed doesn't count. */
static void test_stale_spsr_read_does_not_count(void)
{
    master(0u);
    (void)avr_mem_read8(&machine, AVR_REG_SPSR); /* SPIF still clear here */
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x00u);
    idle(32u);
    (void)avr_mem_read8(&machine, AVR_REG_SPDR);
    CHECK(spif());
}

static void test_wcol_on_an_early_write(void)
{
    probe_t probe = { { 0u }, 0u };

    master(1u << AVR_SPCR_SPR0);
    avr_spi_on_transfer(&machine, probe_xfer, &probe);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x11u);
    idle(50u);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x22u); /* too early */
    CHECK((avr_mem_read8(&machine, AVR_REG_SPSR) & (1u << AVR_SPSR_WCOL)) != 0u);

    idle(78u); /* the first byte still ends on time */
    CHECK(spif());
    CHECK_EQ(probe.count, 1u);
    CHECK_EQ(probe.got[0], 0x11u); /* the second write was lost */

    /* The same sequence that clears SPIF clears WCOL. */
    (void)avr_mem_read8(&machine, AVR_REG_SPSR);
    (void)avr_mem_read8(&machine, AVR_REG_SPDR);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SPSR) & 0xC0u, 0u);
}

static void test_only_spi2x_is_writable(void)
{
    master(0u);
    avr_mem_write8(&machine, AVR_REG_SPSR, 0xFFu);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SPSR), 0x01u);
    avr_mem_write8(&machine, AVR_REG_SPSR, 0x00u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SPSR), 0x00u);
}

static void test_interrupt_with_spie(void)
{
    master(1u << AVR_SPCR_SPIE);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x00u);
    idle(32u);
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_SPI_STC);

    master(0u);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x00u);
    idle(32u);
    CHECK_EQ(avr_irq_pending(&machine), AVR_IRQ_COUNT); /* flagged, not enabled */
}

/* Entering the vector clears SPIF (19.5.2); irq.c's table says so. */
static void test_vector_entry_clears_spif(void)
{
    master(1u << AVR_SPCR_SPIE);
    avr_sreg_set_i(&machine, true);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x00u);
    idle(32u);
    idle(1u); /* the step that takes the interrupt */
    CHECK(!spif());
    CHECK(!avr_sreg_get_i(&machine));
    CHECK(machine.pc >= AVR_IRQ_VECTOR_WORD(AVR_IRQ_SPI_STC));
}

static void test_switching_off_abandons_the_byte(void)
{
    probe_t probe = { { 0u }, 0u };

    master(1u << AVR_SPCR_SPR0);
    avr_spi_on_transfer(&machine, probe_xfer, &probe);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x33u);
    idle(10u);
    avr_mem_write8(&machine, AVR_REG_SPCR, 0x00u);
    idle(200u);
    CHECK(!spif());
    CHECK_EQ(probe.count, 0u);
}

static void test_reset_clears_everything(void)
{
    master(0u);
    avr_mem_write8(&machine, AVR_REG_SPDR, 0x00u);
    (void)avr_reset(&machine);
    CHECK(!machine.spi.busy);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SPCR), 0u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SPSR), 0u);
}

int main(void)
{
    test_byte_at_spr0_takes_128_cycles();
    test_every_divider();
    test_nothing_without_a_device();
    test_no_transfer_unless_enabled_master();
    test_spif_cleared_by_the_read_sequence();
    test_spdr_write_also_completes_the_sequence();
    test_stale_spsr_read_does_not_count();
    test_wcol_on_an_early_write();
    test_only_spi2x_is_writable();
    test_interrupt_with_spie();
    test_vector_entry_clears_spif();
    test_switching_off_abandons_the_byte();
    test_reset_clears_everything();
    TEST_MAIN_END();
}
