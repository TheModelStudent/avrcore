/*
 * Prints a line over the UART, then blinks the LED on PB5 off Timer0.
 *
 *   avr-gcc -mmcu=atmega328p -DF_CPU=16000000UL -Os -o demo.elf demo.c
 *   avr-objcopy -O ihex -R .eeprom demo.elf demo.hex
 *   avrcore-run demo.hex
 */
#include <avr/io.h>
#include <avr/pgmspace.h>

#define BAUD   9600UL
#define UBRR_V ((F_CPU / (16UL * BAUD)) - 1UL)

static const char message[] PROGMEM = "hello from avrcore\n";

static void uart_init(void)
{
    UBRR0H = (unsigned char)(UBRR_V >> 8);
    UBRR0L = (unsigned char)UBRR_V;
    UCSR0B = (1 << TXEN0);
    UCSR0C = (1 << UCSZ01) | (1 << UCSZ00);
}

static void uart_putc(char c)
{
    while (!(UCSR0A & (1 << UDRE0))) {
    }
    UDR0 = (unsigned char)c;
}

int main(void)
{
    uart_init();
    DDRB |= (1 << PB5);
    TCCR0B = (1 << CS02) | (1 << CS00); /* clk/1024 */

    for (const char *p = message;; p++) {
        const char c = (char)pgm_read_byte(p);
        if (c == '\0') {
            break;
        }
        uart_putc(c);
    }

    for (;;) {
        if (TIFR0 & (1 << TOV0)) {
            TIFR0 = (1 << TOV0); /* a written one clears it */
            PINB  = (1 << PB5);  /* a written one toggles PORTB5 */
        }
    }
}
