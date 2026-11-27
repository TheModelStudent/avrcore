/*
 * ATmega328P I/O register map. Every address is a DATA-SPACE address
 * (7810D 8.3, Figure 8-2). Registers at 0x20-0x5F are also reachable at I/O
 * addresses 0x00-0x3F; use AVR_DATA_TO_IO() from avr.h. Registers at
 * 0x60-0xFF have no I/O alias and need LDS/STS/LD/ST.
 *
 * #defines only; no dependency on avr.h.
 */
#ifndef AVRCORE_ATMEGA328P_H
#define AVRCORE_ATMEGA328P_H

/* 7.3.1, 7.5.1 */
#define AVR_REG_SREG 0x5Fu
#define AVR_REG_SPH  0x5Eu
#define AVR_REG_SPL  0x5Du

/* 13.4 */
#define AVR_REG_GPIOR0 0x3Eu
#define AVR_REG_GPIOR1 0x4Au
#define AVR_REG_GPIOR2 0x4Bu

/* 8.6 */
#define AVR_REG_EECR  0x3Fu
#define AVR_REG_EEDR  0x40u
#define AVR_REG_EEARL 0x41u
#define AVR_REG_EEARH 0x42u

#define AVR_EECR_EERE  0u
#define AVR_EECR_EEPE  1u
#define AVR_EECR_EEMPE 2u
#define AVR_EECR_EERIE 3u
#define AVR_EECR_EEPM0 4u
#define AVR_EECR_EEPM1 5u

/* 14.4 */
#define AVR_REG_PINB  0x23u
#define AVR_REG_DDRB  0x24u
#define AVR_REG_PORTB 0x25u
#define AVR_REG_PINC  0x26u
#define AVR_REG_DDRC  0x27u
#define AVR_REG_PORTC 0x28u
#define AVR_REG_PIND  0x29u
#define AVR_REG_DDRD  0x2Au
#define AVR_REG_PORTD 0x2Bu

/* 12.2 */
#define AVR_REG_EIFR   0x3Cu
#define AVR_REG_EIMSK  0x3Du
#define AVR_REG_EICRA  0x69u
#define AVR_REG_PCIFR  0x3Bu
#define AVR_REG_PCICR  0x68u
#define AVR_REG_PCMSK0 0x6Bu
#define AVR_REG_PCMSK1 0x6Cu
#define AVR_REG_PCMSK2 0x6Du

/* 15.9 */
#define AVR_REG_TCCR0A 0x44u
#define AVR_REG_TCCR0B 0x45u
#define AVR_REG_TCNT0  0x46u
#define AVR_REG_OCR0A  0x47u
#define AVR_REG_OCR0B  0x48u
#define AVR_REG_TIMSK0 0x6Eu
#define AVR_REG_TIFR0  0x35u

/* 17.4.1 */
#define AVR_REG_GTCCR 0x43u

/* 16.11 */
#define AVR_REG_TCCR1A 0x80u
#define AVR_REG_TCCR1B 0x81u
#define AVR_REG_TCCR1C 0x82u
#define AVR_REG_TCNT1L 0x84u
#define AVR_REG_TCNT1H 0x85u
#define AVR_REG_ICR1L  0x86u
#define AVR_REG_ICR1H  0x87u
#define AVR_REG_OCR1AL 0x88u
#define AVR_REG_OCR1AH 0x89u
#define AVR_REG_OCR1BL 0x8Au
#define AVR_REG_OCR1BH 0x8Bu
#define AVR_REG_TIMSK1 0x6Fu
#define AVR_REG_TIFR1  0x36u

/* 18.11 */
#define AVR_REG_TCCR2A 0xB0u
#define AVR_REG_TCCR2B 0xB1u
#define AVR_REG_TCNT2  0xB2u
#define AVR_REG_OCR2A  0xB3u
#define AVR_REG_OCR2B  0xB4u
#define AVR_REG_ASSR   0xB6u
#define AVR_REG_TIMSK2 0x70u
#define AVR_REG_TIFR2  0x37u

/* 20.11 */
#define AVR_REG_UDR0   0xC6u
#define AVR_REG_UCSR0A 0xC0u
#define AVR_REG_UCSR0B 0xC1u
#define AVR_REG_UCSR0C 0xC2u
#define AVR_REG_UBRR0L 0xC4u
#define AVR_REG_UBRR0H 0xC5u

#define AVR_UCSR0A_MPCM0 0u
#define AVR_UCSR0A_U2X0  1u
#define AVR_UCSR0A_UPE0  2u
#define AVR_UCSR0A_DOR0  3u
#define AVR_UCSR0A_FE0   4u
#define AVR_UCSR0A_UDRE0 5u
#define AVR_UCSR0A_TXC0  6u
#define AVR_UCSR0A_RXC0  7u

#define AVR_UCSR0B_TXB80  0u
#define AVR_UCSR0B_RXB80  1u
#define AVR_UCSR0B_UCSZ02 2u
#define AVR_UCSR0B_TXEN0  3u
#define AVR_UCSR0B_RXEN0  4u
#define AVR_UCSR0B_UDRIE0 5u
#define AVR_UCSR0B_TXCIE0 6u
#define AVR_UCSR0B_RXCIE0 7u

/* 19.5 */
#define AVR_REG_SPCR 0x4Cu
#define AVR_REG_SPSR 0x4Du
#define AVR_REG_SPDR 0x4Eu

#define AVR_SPCR_SPR0 0u
#define AVR_SPCR_SPR1 1u
#define AVR_SPCR_CPHA 2u
#define AVR_SPCR_CPOL 3u
#define AVR_SPCR_MSTR 4u
#define AVR_SPCR_DORD 5u
#define AVR_SPCR_SPE  6u
#define AVR_SPCR_SPIE 7u

#define AVR_SPSR_SPI2X 0u
#define AVR_SPSR_WCOL  6u
#define AVR_SPSR_SPIF  7u

/* 22.9 */
#define AVR_REG_TWBR  0xB8u
#define AVR_REG_TWSR  0xB9u
#define AVR_REG_TWAR  0xBAu
#define AVR_REG_TWDR  0xBBu
#define AVR_REG_TWCR  0xBCu
#define AVR_REG_TWAMR 0xBDu

/* 23.3, 24.9 */
#define AVR_REG_ACSR   0x50u
#define AVR_REG_ADCL   0x78u
#define AVR_REG_ADCH   0x79u
#define AVR_REG_ADCSRA 0x7Au
#define AVR_REG_ADCSRB 0x7Bu
#define AVR_REG_ADMUX  0x7Cu
#define AVR_REG_DIDR0  0x7Eu
#define AVR_REG_DIDR1  0x7Fu

#define AVR_ADCSRA_ADPS0 0u   /* ADPS2:0 in bits 2:0 */
#define AVR_ADCSRA_ADIE  3u
#define AVR_ADCSRA_ADIF  4u
#define AVR_ADCSRA_ADATE 5u
#define AVR_ADCSRA_ADSC  6u
#define AVR_ADCSRA_ADEN  7u

#define AVR_ADMUX_ADLAR 5u    /* MUX3:0 in bits 3:0, REFS1:0 in bits 7:6 */

/* 9.12, 10.11, 11.9, 13.4, 27.9 */
#define AVR_REG_SMCR   0x53u
#define AVR_REG_MCUSR  0x54u
#define AVR_REG_MCUCR  0x55u
#define AVR_REG_SPMCSR 0x57u
#define AVR_REG_WDTCSR 0x60u
#define AVR_REG_CLKPR  0x61u
#define AVR_REG_PRR    0x64u
#define AVR_REG_OSCCAL 0x66u

#endif /* AVRCORE_ATMEGA328P_H */
