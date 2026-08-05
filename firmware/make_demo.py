#!/usr/bin/env python3
"""
Builds demo.hex, so the demo works for people who don't have avr-gcc handy.

Only covers the dozen or so instructions this one program uses. If you do have
a toolchain, build demo.c instead; running real compiler output through the
emulator is a better test than replaying encodings I picked myself.
"""

UCSR0A, UCSR0B, UCSR0C = 0xC0, 0xC1, 0xC2
UBRR0L, UBRR0H, UDR0 = 0xC4, 0xC5, 0xC6
DDRB_IO, PINB_IO = 0x04, 0x03
TCCR0B, TIFR0 = 0x45, 0x35   # data addresses
TCCR0B_IO, TIFR0_IO = 0x25, 0x15

MESSAGE = b"hello from avrcore\n"


def ldi(d, k):      return 0xE000 | ((k >> 4) & 0xF) << 8 | ((d - 16) & 0xF) << 4 | (k & 0xF)
def sts(addr, r):   return [0x9200 | (r & 0x1F) << 4, addr]
def lds(d, addr):   return [0x9000 | (d & 0x1F) << 4, addr]
def out(a, r):      return 0xB800 | ((a >> 4) & 3) << 9 | (r & 0x1F) << 4 | (a & 0xF)
def lpm_z_inc(d):   return 0x9000 | (d & 0x1F) << 4 | 0x5
def tst(d):         return 0x2000 | ((d >> 4) & 1) << 9 | (d & 0x1F) << 4 | (d & 0xF)
def breq(k):        return 0xF000 | (k & 0x7F) << 3 | 1
def sbrs(r, b):     return 0xFE00 | (r & 0x1F) << 4 | b
def rjmp(k):        return 0xC000 | (k & 0xFFF)
def dec(d):         return 0x9400 | (d & 0x1F) << 4 | 0xA
def brne(k):        return 0xF400 | (k & 0x7F) << 3 | 1


def assemble():
    code = []

    def emit(*words):
        for w in words:
            if isinstance(w, list):
                code.extend(w)
            else:
                code.append(w)

    # USART0: 9600 baud at 16 MHz, 8N1, transmitter on. 7810D 20.5.
    emit(ldi(16, 0))
    emit(sts(UBRR0H, 16))
    emit(ldi(16, 103))
    emit(sts(UBRR0L, 16))
    emit(ldi(16, 0x08))          # TXEN0
    emit(sts(UCSR0B, 16))
    emit(ldi(16, 0x06))          # UCSZ01:0 -- 8 data bits
    emit(sts(UCSR0C, 16))

    # PB5 as an output, the pin the Arduino Uno LED sits on.
    emit(ldi(16, 0x20))
    emit(out(DDRB_IO, 16))

    # Timer0, clk/1024, so the overflow flag paces the blink.
    emit(ldi(16, 0x05))
    emit(out(TCCR0B_IO, 16))

    string_addr_placeholder = len(code)
    emit(ldi(30, 0), ldi(31, 0))  # patched once the string address is known

    loop = len(code)
    emit(lpm_z_inc(17))
    emit(tst(17))
    done_branch = len(code)
    emit(breq(0))                 # patched below

    wait = len(code)
    emit(lds(18, UCSR0A))
    emit(sbrs(18, 5))             # UDRE0
    emit(rjmp(wait - (len(code) + 1)))
    emit(sts(UDR0, 17))
    emit(rjmp(loop - (len(code) + 1)))

    done = len(code)
    code[done_branch] = breq(done - (done_branch + 1))

    # Blink forever, one toggle per Timer0 overflow.
    spin = len(code)
    emit(lds(18, TIFR0))
    emit(sbrs(18, 0))             # TOV0
    emit(rjmp(spin - (len(code) + 1)))
    emit(ldi(16, 0x01))
    emit(out(TIFR0_IO, 16))       # write one to clear
    emit(ldi(16, 0x20))
    emit(out(PINB_IO, 16))        # writing PINx toggles PORTx (14.2.2)
    emit(rjmp(spin - (len(code) + 1)))

    string_word = len(code)
    data = MESSAGE + b"\0"
    if len(data) % 2:
        data += b"\0"
    for i in range(0, len(data), 2):
        code.append(data[i] | data[i + 1] << 8)

    byte_addr = string_word * 2
    code[string_addr_placeholder] = ldi(30, byte_addr & 0xFF)
    code[string_addr_placeholder + 1] = ldi(31, (byte_addr >> 8) & 0xFF)
    return code


def to_ihex(words):
    raw = bytearray()
    for w in words:
        raw.append(w & 0xFF)
        raw.append(w >> 8)

    lines = []
    for offset in range(0, len(raw), 16):
        chunk = raw[offset:offset + 16]
        rec = [len(chunk), (offset >> 8) & 0xFF, offset & 0xFF, 0x00] + list(chunk)
        rec.append((-sum(rec)) & 0xFF)
        lines.append(":" + "".join("%02X" % b for b in rec))
    lines.append(":00000001FF")
    return "\n".join(lines) + "\n"


if __name__ == "__main__":
    import os
    here = os.path.dirname(os.path.abspath(__file__))
    words = assemble()
    with open(os.path.join(here, "demo.hex"), "w") as fh:
        fh.write(to_ihex(words))
    print("wrote demo.hex: %d words" % len(words))
