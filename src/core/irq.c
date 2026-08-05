#include "avrcore/atmega328p.h"
#include "avrcore/irq.h"

#include "internal.h"

/*
 * One row per vector: where its flag bit lives, where its enable bit lives,
 * and whether vector entry clears the flag.
 *
 * flag_addr 0 means the source has no flag register bit -- EE READY and SPM
 * READY are level-driven off EECR.EEPE and SPMCSR.SPMEN, and RESET is not an
 * interrupt in this sense. Those rows carry a level_of address instead.
 */
typedef struct {
    uint16_t flag_addr;
    uint8_t  flag_bit;
    uint16_t mask_addr;
    uint8_t  mask_bit;
    bool     clear_on_entry;
    uint16_t level_addr; /* pending while this bit is CLEAR; 0 if unused */
    uint8_t  level_bit;
} irq_row_t;

/* 7810D Table 11-6 and the individual peripheral register descriptions. */
static const irq_row_t irq_table[AVR_IRQ_COUNT] = {
    /* RESET */          { 0u, 0u, 0u, 0u, false, 0u, 0u },
    /* INT0 */           { AVR_REG_EIFR,  0u, AVR_REG_EIMSK,  0u, true,  0u, 0u },
    /* INT1 */           { AVR_REG_EIFR,  1u, AVR_REG_EIMSK,  1u, true,  0u, 0u },
    /* PCINT0 */         { AVR_REG_PCIFR, 0u, AVR_REG_PCICR,  0u, true,  0u, 0u },
    /* PCINT1 */         { AVR_REG_PCIFR, 1u, AVR_REG_PCICR,  1u, true,  0u, 0u },
    /* PCINT2 */         { AVR_REG_PCIFR, 2u, AVR_REG_PCICR,  2u, true,  0u, 0u },
    /* WDT */            { AVR_REG_WDTCSR, 7u, AVR_REG_WDTCSR, 6u, true, 0u, 0u },
    /* TIMER2_COMPA */   { AVR_REG_TIFR2, 1u, AVR_REG_TIMSK2, 1u, true,  0u, 0u },
    /* TIMER2_COMPB */   { AVR_REG_TIFR2, 2u, AVR_REG_TIMSK2, 2u, true,  0u, 0u },
    /* TIMER2_OVF */     { AVR_REG_TIFR2, 0u, AVR_REG_TIMSK2, 0u, true,  0u, 0u },
    /* TIMER1_CAPT */    { AVR_REG_TIFR1, 5u, AVR_REG_TIMSK1, 5u, true,  0u, 0u },
    /* TIMER1_COMPA */   { AVR_REG_TIFR1, 1u, AVR_REG_TIMSK1, 1u, true,  0u, 0u },
    /* TIMER1_COMPB */   { AVR_REG_TIFR1, 2u, AVR_REG_TIMSK1, 2u, true,  0u, 0u },
    /* TIMER1_OVF */     { AVR_REG_TIFR1, 0u, AVR_REG_TIMSK1, 0u, true,  0u, 0u },
    /* TIMER0_COMPA */   { AVR_REG_TIFR0, 1u, AVR_REG_TIMSK0, 1u, true,  0u, 0u },
    /* TIMER0_COMPB */   { AVR_REG_TIFR0, 2u, AVR_REG_TIMSK0, 2u, true,  0u, 0u },
    /* TIMER0_OVF */     { AVR_REG_TIFR0, 0u, AVR_REG_TIMSK0, 0u, true,  0u, 0u },
    /* SPI_STC */        { AVR_REG_SPSR,  7u, AVR_REG_SPCR,   7u, true,  0u, 0u },
    /* USART_RX */       { AVR_REG_UCSR0A, 7u, AVR_REG_UCSR0B, 7u, false, 0u, 0u },
    /* USART_UDRE */     { AVR_REG_UCSR0A, 5u, AVR_REG_UCSR0B, 5u, false, 0u, 0u },
    /* USART_TX */       { AVR_REG_UCSR0A, 6u, AVR_REG_UCSR0B, 6u, true,  0u, 0u },
    /* ADC */            { AVR_REG_ADCSRA, 4u, AVR_REG_ADCSRA, 3u, true,  0u, 0u },
    /* EE_READY */       { 0u, 0u, AVR_REG_EECR, 3u, false, AVR_REG_EECR, 1u },
    /* ANALOG_COMP */    { AVR_REG_ACSR,  4u, AVR_REG_ACSR,   3u, true,  0u, 0u },
    /* TWI */            { AVR_REG_TWCR,  7u, AVR_REG_TWCR,   0u, false, 0u, 0u },
    /* SPM_READY */      { 0u, 0u, AVR_REG_SPMCSR, 7u, false, AVR_REG_SPMCSR, 0u }
};

static uint8_t io_peek(const avr_t *a, uint16_t addr)
{
    return a->io[addr - AVR_IO_BASE];
}

static void io_poke(avr_t *a, uint16_t addr, uint8_t value)
{
    a->io[addr - AVR_IO_BASE] = value;
}

static bool bit_set(const avr_t *a, uint16_t addr, uint8_t bit)
{
    return avr_bit(io_peek(a, addr), bit);
}

avr_irq_t avr_irq_pending(const avr_t *a)
{
    for (unsigned int i = 1u; i < (unsigned int)AVR_IRQ_COUNT; i++) {
        const irq_row_t *row = &irq_table[i];

        if (!bit_set(a, row->mask_addr, row->mask_bit)) {
            continue;
        }
        if (row->flag_addr != 0u) {
            if (bit_set(a, row->flag_addr, row->flag_bit)) {
                return (avr_irq_t)i;
            }
        } else if (row->level_addr != 0u) {
            if (!bit_set(a, row->level_addr, row->level_bit)) {
                return (avr_irq_t)i;
            }
        }
    }
    return AVR_IRQ_COUNT;
}

void avr_irq_raise(avr_t *a, avr_irq_t irq)
{
    const irq_row_t *row;

    if ((unsigned int)irq >= (unsigned int)AVR_IRQ_COUNT) {
        return;
    }
    row = &irq_table[irq];
    if (row->flag_addr == 0u) {
        return;
    }
    io_poke(a, row->flag_addr, (uint8_t)(io_peek(a, row->flag_addr) | (uint8_t)(1u << row->flag_bit)));
}

void avr_irq_clear(avr_t *a, avr_irq_t irq)
{
    const irq_row_t *row;

    if ((unsigned int)irq >= (unsigned int)AVR_IRQ_COUNT) {
        return;
    }
    row = &irq_table[irq];
    if (row->flag_addr == 0u) {
        return;
    }
    io_poke(a, row->flag_addr, (uint8_t)(io_peek(a, row->flag_addr) & (uint8_t)~(1u << row->flag_bit)));
}

bool avr_irq_is_flagged(const avr_t *a, avr_irq_t irq)
{
    const irq_row_t *row;

    if ((unsigned int)irq >= (unsigned int)AVR_IRQ_COUNT) {
        return false;
    }
    row = &irq_table[irq];
    if (row->flag_addr != 0u) {
        return bit_set(a, row->flag_addr, row->flag_bit);
    }
    if (row->level_addr != 0u) {
        return !bit_set(a, row->level_addr, row->level_bit);
    }
    return false;
}

uint8_t avr_irq_enter(avr_t *a, avr_irq_t irq)
{
    uint16_t sp;

    if ((unsigned int)irq >= (unsigned int)AVR_IRQ_COUNT) {
        return 0u;
    }

    if (irq_table[irq].clear_on_entry) {
        avr_irq_clear(a, irq);
    }

    sp = a->sp;
    if (sp < AVR_SRAM_BASE + 1u) {
        a->warnings.stack_overflow++;
    }
    a->sram[(sp - AVR_SRAM_BASE) & (AVR_SRAM_BYTES - 1u)] = (uint8_t)(a->pc & 0xFFu);
    sp--;
    a->sram[(sp - AVR_SRAM_BASE) & (AVR_SRAM_BYTES - 1u)] = (uint8_t)(a->pc >> 8);
    sp--;
    a->sp = sp;

    avr_sreg_set_i(a, false);
    a->pc = AVR_IRQ_VECTOR_WORD(irq);

    return 4u; /* 7810D 11.7.1 */
}

bool avr_irq_flag_masks(uint16_t data_addr, uint8_t *w1c, uint8_t *writable)
{
    uint8_t clear_bits = 0u;
    uint8_t write_bits = 0xFFu;

    switch (data_addr) {
    case AVR_REG_TIFR0: clear_bits = 0x07u; write_bits = 0x00u; break;
    case AVR_REG_TIFR1: clear_bits = 0x27u; write_bits = 0x00u; break;
    case AVR_REG_TIFR2: clear_bits = 0x07u; write_bits = 0x00u; break;
    case AVR_REG_EIFR:  clear_bits = 0x03u; write_bits = 0x00u; break;
    case AVR_REG_PCIFR: clear_bits = 0x07u; write_bits = 0x00u; break;
    /* 20.11.2: RXC0, UDRE0 and the error bits are read-only; only TXC0 is
     * write-one-to-clear, and U2X0/MPCM0 are ordinary read-write. */
    case AVR_REG_UCSR0A: clear_bits = 0x40u; write_bits = 0x03u; break;
    default:
        if (w1c != NULL) { *w1c = 0u; }
        if (writable != NULL) { *writable = 0xFFu; }
        return false;
    }

    if (w1c != NULL) { *w1c = clear_bits; }
    if (writable != NULL) { *writable = write_bits; }
    return true;
}
