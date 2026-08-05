#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"
#include "harness.h"

static avr_t machine;

static void test_register_aliasing(void)
{
    (void)avr_init(&machine);

    /* 7810D 8.3: R0..R31 are also data addresses 0x0000..0x001F. */
    for (unsigned i = 0u; i < AVR_NUM_REGS; i++) {
        machine.r[i] = (uint8_t)(i + 1u);
        CHECK_EQ(avr_mem_read8(&machine, (uint16_t)i), i + 1u);
    }
    avr_mem_write8(&machine, 5u, 0xA5u);
    CHECK_EQ(machine.r[5], 0xA5u);
}

static void test_sreg_and_sp_have_one_home(void)
{
    (void)avr_init(&machine);

    machine.sreg = 0x5Au;
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SREG), 0x5Au);
    avr_mem_write8(&machine, AVR_REG_SREG, 0xC3u);
    CHECK_EQ(machine.sreg, 0xC3u);

    machine.sp = 0x08FFu;
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SPL), 0xFFu);
    CHECK_EQ(avr_mem_read8(&machine, AVR_REG_SPH), 0x08u);

    avr_mem_write8(&machine, AVR_REG_SPL, 0x34u);
    avr_mem_write8(&machine, AVR_REG_SPH, 0x02u);
    CHECK_EQ(machine.sp, 0x0234u);
}

static void test_sram_range(void)
{
    (void)avr_init(&machine);

    avr_mem_write8(&machine, AVR_SRAM_BASE, 0x11u);
    avr_mem_write8(&machine, AVR_RAMEND, 0x22u);
    CHECK_EQ(machine.sram[0], 0x11u);
    CHECK_EQ(machine.sram[AVR_SRAM_BYTES - 1u], 0x22u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_SRAM_BASE), 0x11u);
    CHECK_EQ(avr_mem_read8(&machine, AVR_RAMEND), 0x22u);
}

static void test_unmapped_space(void)
{
    (void)avr_init(&machine);

    /* Above RAMEND reads 0xFF and swallows writes, but counts both. */
    CHECK_EQ(avr_mem_read8(&machine, (uint16_t)(AVR_RAMEND + 1u)), 0xFFu);
    CHECK_EQ(machine.warnings.oob_reads, 1u);

    avr_mem_write8(&machine, 0x0FFFu, 0x42u);
    CHECK_EQ(machine.warnings.oob_writes, 1u);
    CHECK_EQ(avr_mem_read8(&machine, 0x0FFFu), 0xFFu);
}

/* 7810D 11.7: in a flag register, a written ONE clears and a written ZERO
 * does nothing -- the opposite of every other register on the part. */
static void test_write_one_to_clear(void)
{
    uint8_t w1c, writable;

    (void)avr_init(&machine);

    avr_irq_raise(&machine, AVR_IRQ_TIMER0_OVF);
    avr_irq_raise(&machine, AVR_IRQ_TIMER0_COMPA);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_OVF));
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_COMPA));

    /* Writing zeros leaves both set. */
    avr_mem_write8(&machine, AVR_REG_TIFR0, 0x00u);
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_OVF));
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_COMPA));

    /* Writing a one to TOV0 clears only TOV0. */
    avr_mem_write8(&machine, AVR_REG_TIFR0, 0x01u);
    CHECK(!avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_OVF));
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_COMPA));

    /* The idiom firmware gets wrong: &= ~mask does nothing at all. */
    avr_irq_raise(&machine, AVR_IRQ_TIMER0_OVF);
    avr_mem_write8(&machine, AVR_REG_TIFR0,
                   (uint8_t)(avr_mem_read8(&machine, AVR_REG_TIFR0) & (uint8_t)~0x01u));
    CHECK(avr_irq_is_flagged(&machine, AVR_IRQ_TIMER0_OVF));

    CHECK(avr_irq_flag_masks(AVR_REG_TIFR1, &w1c, &writable));
    CHECK_EQ(w1c, 0x27u);
    CHECK_EQ(writable, 0x00u);
    CHECK(!avr_irq_flag_masks(AVR_REG_PORTB, &w1c, &writable));
    CHECK_EQ(w1c, 0x00u);
    CHECK_EQ(writable, 0xFFu);
}

static void test_load_flash(void)
{
    static const uint8_t image[4] = { 0x0Du, 0xC0u, 0x1Cu, 0xC0u };

    (void)avr_init(&machine);

    CHECK_EQ(avr_load_flash(&machine, 0u, image, sizeof(image)), AVR_OK);
    CHECK_EQ(machine.flash[0], 0xC00Du); /* little-endian per word */
    CHECK_EQ(machine.flash[1], 0xC01Cu);

    CHECK_EQ(avr_load_flash(&machine, 1u, image, 2u), AVR_ERR_BAD_SIZE);
    CHECK_EQ(avr_load_flash(&machine, 0u, image, 3u), AVR_ERR_BAD_SIZE);
    CHECK_EQ(avr_load_flash(&machine, AVR_FLASH_BYTES, image, 2u), AVR_ERR_BAD_SIZE);
    CHECK_EQ(avr_load_flash(&machine, AVR_FLASH_BYTES - 2u, image, 2u), AVR_OK);
    CHECK_EQ(avr_load_flash(NULL, 0u, image, 2u), AVR_ERR_NULL_ARG);
}

static void test_reset_preserves_memories(void)
{
    (void)avr_init(&machine);

    machine.flash[10]  = 0x1234u;
    machine.sram[10]   = 0x56u;
    machine.eeprom[10] = 0x78u;
    machine.r[10]      = 0x9Au;
    machine.sreg       = 0xFFu;
    machine.cycles     = 999u;

    CHECK_EQ(avr_reset(&machine), AVR_OK);

    /* 7810D 11.2: a reset clears the core, not the memories. */
    CHECK_EQ(machine.flash[10], 0x1234u);
    CHECK_EQ(machine.sram[10], 0x56u);
    CHECK_EQ(machine.eeprom[10], 0x78u);
    CHECK_EQ(machine.r[10], 0u);
    CHECK_EQ(machine.sreg, 0u);
    CHECK_EQ(machine.pc, 0u);
    CHECK_EQ(machine.sp, AVR_RAMEND);
    CHECK_EQ(machine.cycles, 0u);
}

static void test_accessors(void)
{
    uint8_t value = 0u;

    (void)avr_init(&machine);

    CHECK_EQ(avr_write_reg(&machine, 31u, 0x77u), AVR_OK);
    CHECK_EQ(avr_read_reg(&machine, 31u, &value), AVR_OK);
    CHECK_EQ(value, 0x77u);
    CHECK_EQ(avr_read_reg(&machine, 32u, &value), AVR_ERR_BAD_REGISTER);
    CHECK_EQ(avr_write_reg(&machine, 32u, 0u), AVR_ERR_BAD_REGISTER);
    CHECK_EQ(avr_read_reg(&machine, 0u, NULL), AVR_ERR_NULL_ARG);
    CHECK_EQ(avr_init(NULL), AVR_ERR_NULL_ARG);

    /* avr_result_str never returns NULL, including out of range. */
    for (int i = 0; i < 12; i++) {
        CHECK(avr_result_str((avr_result_t)i) != NULL);
    }
}

/* X, Y and Z alias fixed register pairs; getting the byte order wrong here
 * breaks every pointer dereference avr-gcc emits. */
static void test_pointer_registers(void)
{
    (void)avr_init(&machine);

    avr_set_x(&machine, 0x1234u);
    CHECK_EQ(machine.r[AVR_R_XL], 0x34u);
    CHECK_EQ(machine.r[AVR_R_XH], 0x12u);
    CHECK_EQ(avr_get_x(&machine), 0x1234u);

    avr_set_y(&machine, 0xBEEFu);
    CHECK_EQ(machine.r[28], 0xEFu);
    CHECK_EQ(machine.r[29], 0xBEu);
    CHECK_EQ(avr_get_y(&machine), 0xBEEFu);

    avr_set_z(&machine, 0x00FFu);
    CHECK_EQ(machine.r[30], 0xFFu);
    CHECK_EQ(machine.r[31], 0x00u);
    CHECK_EQ(avr_get_z(&machine), 0x00FFu);
}

int main(void)
{
    test_register_aliasing();
    test_sreg_and_sp_have_one_home();
    test_sram_range();
    test_unmapped_space();
    test_write_one_to_clear();
    test_load_flash();
    test_reset_preserves_memories();
    test_accessors();
    test_pointer_registers();
    TEST_MAIN_END();
}
