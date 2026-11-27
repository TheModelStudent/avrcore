# avrcore

An ATmega328P emulator written from scratch in C99.

[![ci](https://github.com/TheModelStudent/avrcore/actions/workflows/ci.yml/badge.svg)](https://github.com/TheModelStudent/avrcore/actions/workflows/ci.yml)
![C99](https://img.shields.io/badge/C-99-blue)
![no dependencies](https://img.shields.io/badge/dependencies-none-brightgreen)
![licence MIT](https://img.shields.io/badge/licence-MIT-blue)

It runs real `avr-gcc` output. Load a hex file, give it a clock, and it
executes instruction by instruction with the cycle counts from the datasheet,
driving simulated timers, a USART, SPI, the ADC, GPIO pins and the interrupt
controller as it goes. A separate device library adds an MCP2515 CAN
controller, and `avrcore-node` puts a whole board on a Linux CAN bus in real
time.

```console
$ avrcore-run firmware/demo.hex --cycles 8000000
hello from avrcore

--- 8000001 cycles (0.500 s at 16000000 Hz) ---
```

That output came out of a simulated UART. The firmware polled `UDRE0`, wrote a
byte at a time to `UDR0`, and each one took a full 9600-baud frame to shift
out before the host callback saw it.

## Building

You need CMake 3.16 or newer and a C compiler. That's it, there are no
dependencies.

```sh
cmake -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

You get `libavrcore.a`, `libavrcore_devices.a`, the `avrcore-run` command line
tool, on Linux `avrcore-node`, and the tests.

## Where to start reading

`src/core/flags.c` and `tests/test_flags.c`. The first transcribes the status
register expressions out of the instruction set manual, the second derives the
same answers a different way and compares them across all 65,536 operand pairs
for ADD, SUB and SBC. Then `src/core/irq.c`, which is the part I'd defend in an
interview.

## Why it's built this way

The core has a few rules I stuck to throughout:

**No dynamic allocation.** There isn't a single `malloc` under `src/core/`.
The whole machine is one struct that you own and put wherever you like. It's
about 36 KB, mostly the flash array, so make it a global or a static rather
than a local unless you enjoy stack overflows.

**No I/O.** The core can't print, can't open a file, can't read the clock.
Everything that crosses the boundary of the chip does it through a callback
you register. That keeps it freestanding-friendly and, more usefully, means
the tests can watch every byte that leaves the UART without touching a
terminal.

**No globals.** Nothing mutable at file scope, no function-local statics
holding state. Two `avr_t` instances run side by side without knowing about
each other.

**C99, warnings as errors.** `-Wall -Wextra -Wpedantic -Werror -Wconversion
-Wsign-conversion -Wshadow`, clean at both `-O0` and `-O2`.

Comments cite the ATmega328P datasheet (Atmel doc 7810D) by section number, so
you can check any behaviour against the document rather than taking my word
for it.

## Using it as a library

```c
#include "avrcore/avr.h"
#include "avrcore/peripherals.h"

static avr_t avr;   /* 36 KB, so not a local */

static void on_tx(void *ctx, uint8_t byte) { (void)ctx; putchar(byte); }

int main(void)
{
    avr_init(&avr);
    avr.f_cpu = 16000000u;

    avr_load_flash(&avr, 0, image, image_len);
    avr_usart_on_tx(&avr, on_tx, NULL);

    return avr_run_cycles(&avr, 16000000u) == AVR_OK ? 0 : 1;
}
```

Anything that can fail returns an `avr_result_t`, and `avr_result_str()` turns
one into a message without allocating.

## What's in here

```
include/avrcore/   the public headers, all an embedder needs
src/core/          the emulator itself
src/devices/       chips a board puts next to it: the MCP2515
src/tools/         hex loader, disassembler, CLI, avrcore-node
tests/             ten suites
firmware/          a demo image and the C it came from
```

## What it models

**The CPU.** Every opcode the 328P actually implements, with the cycle counts
from section 32. That includes the extra cycle a taken branch costs, and the
fact that skipping a 32-bit instruction costs one more than skipping a 16-bit
one. Instructions that belong to other AVR parts (`ELPM`, `EIJMP`, the XMEGA
ones) decode as illegal, which is what the hardware does.

**Interrupts.** All 26 vectors, priority by vector address like the real chip.
The thing I'm happiest with here is that there's no "pending interrupts"
bitmap. An interrupt is pending exactly when its flag and enable bits are
both set, and those are just I/O registers, so it gets recomputed from them
every step. Firmware that clears a flag by hand or masks something mid-flight
gets correct behaviour for free instead of me having to remember to mirror
every change.

The one-instruction-after-`SEI` rule is in there too, and it's implemented by
watching the I bit for a 0 to 1 transition rather than special-casing `SEI`.
That way `out 0x3f, r16` and `bset 7` get the rule as well, which is the bit
hand-rolled implementations usually miss.

**Timers.** Timer0 and Timer1, all the waveform modes, every TOP source, OCR
double buffering, and the prescaler they share. Timer1's 16-bit registers go
through the single shared TEMP byte, so interleaving two 16-bit accesses
corrupts them the same way it does on silicon.

**USART0.** Baud generator, 5 to 9 data bits, parity and stop bit settings,
the two-deep receive FIFO with overrun detection. A byte shows up on the wire
one full frame time after you write it, not instantly.

**GPIO.** Three ports with direction, pull-ups, external pins a host can drive,
and the "write a one to PINx to toggle PORTx" trick.

**EEPROM.** The `EEMPE` then `EEPE` handshake with its four-cycle window, the
3.4 ms write time, and the four-cycle stall `EERE` puts on the CPU.

**SPI, as a master.** Writing `SPDR` with `SPE` and `MSTR` set shifts a byte
out over 8 SCK periods: 8 × 4, 16, 64 or 128 cycles by `SPR1:0`, half that with
`SPI2X`. At the end the byte from MISO is in `SPDR` and `SPIF` is up. `SPIF`
clears the way the datasheet says, by reading `SPSR` with it set and then
touching `SPDR`, or by entering the interrupt. A write during a transfer sets
`WCOL` and goes nowhere. The other end of the wire is a callback that gets the
byte sent and returns the byte received; chip select is an ordinary GPIO.

**The ADC.** A conversion takes 13 ADC clocks, 25 for the first one after
`ADEN` goes up, at the clock `ADPS2:0` selects, so at /128 that is 3,200 and
then 1,664 CPU cycles. The pin voltage comes from a callback in counts; the
bandgap and ground channels answer themselves. `ADLAR`, the write-one-to-clear
`ADIF`, and the rule that reading `ADCL` freezes the result until `ADCH` is
read (a conversion that ends in between is lost) are all there.

**An MCP2515** (`src/devices/`, its own library). The SPI instruction set,
the register file, operation modes, three transmit and two receive buffers,
their interrupt flags and the INT line. It knows nothing about `avr_t`; the
host wires it to the SPI callback and a GPIO, which is what keeps the core free
of board-level parts. The header lists what it leaves out.

## What it doesn't

Being upfront about this:

- Timer2 and TWI aren't implemented. Their registers exist as plain storage
  and their vectors work if something raises them, but the peripherals
  themselves do nothing.
- SPI slave mode isn't modelled, nor is the SS pin pushing a master back into
  slave mode. `DORD`, `CPOL` and `CPHA` are stored and change nothing, since
  there is no wire to get them wrong on.
- The ADC does single conversions only: no auto-trigger or free running, no
  noise reduction mode, and no reference voltage. The host answers in counts.
- `SPM` decodes but doesn't run. Self-programming needs the boot loader
  section, which I haven't done.
- Sleep is modelled as "the CPU stops fetching". The clock keeps running so
  peripherals still tick and an interrupt still wakes it, but the individual
  sleep modes aren't distinguished.
- No analog comparator, no brown-out detection.
- A sleeping CPU still costs one emulator step per cycle. At 16 MHz in real
  time that is about a third of one host core, a little more than a busy
  loop.

## Tests

Ten suites, run with `ctest`.

The decoder test walks all 65,536 possible instruction words and checks
structural invariants on every one, then spot-checks specific encodings
against the instruction set manual, then confirms the encodings belonging to
other AVR parts get rejected.

The flags test is the one I'd point at. Flag handling is where emulators go
quietly wrong, so `flags.c` transcribes the Boolean expressions straight out
of the manual, and the test recomputes the same answers a completely different
way, using wider integers. Then it compares them across the entire 256×256
input space for ADD, SUB and SBC. Two independent derivations agreeing
everywhere is a much stronger signal than either one passing a handful of
cases, because a typo would have to appear in both.

The rest cover the memory map, instruction semantics and cycle costs, vector
dispatch, and the peripherals. The integration suite runs whole programs and
checks them against timings worked out from the datasheet by hand: a UART byte
has to land exactly 16 × (UBRR+1) × 10 cycles after the write, Timer0 at
clk/1024 has to toggle a pin 61 times per simulated second. The SPI and ADC
suites pin the same kind of numbers: a byte at `SPR0` takes exactly 128 cycles,
the first conversion at /128 exactly 3,200. The MCP2515 suite replays a real
node firmware's start-up and its first frame byte for byte.

CI runs everything on Linux and macOS, plus once more under ASan and UBSan.

## The CLI

```console
$ avrcore-run --help
usage: avrcore-run [options] <image.hex>

  --cycles N   stop after N cycles (default 16000000, one second at 16 MHz)
  --freq HZ    system clock, default 16000000
  --trace      print each instruction as it executes
  --disasm     disassemble the loaded image and exit
  --quiet      suppress the end-of-run summary
```

`--disasm` follows `avr-objdump` conventions, including printing the assembler
aliases the encoding can't distinguish:

```console
$ avrcore-run --disasm firmware/demo.hex
     0:	e000     	ldi r16, 0x00
     2:	9300 00c5	sts 0x00C5, r16
    ...
    24:	9115     	lpm r17, Z+
    26:	2311     	tst r17
    28:	f039     	breq .+14	; 0x0038
    2a:	9120 00c0	lds r18, 0x00C0
    2e:	ff25     	sbrs r18, 5
    30:	cffc     	rjmp .-8	; 0x002A
```

## A board on a CAN bus: avrcore-node

```sh
avrcore-node --hex csn.hex --can vcan0 --udp 47011 [--freq 16000000]
```

An ATmega328P with an MCP2515 on its SPI port (chip select on PB2, INT on
PD2) and four 10 kΩ NTC thermistors on ADC0 to ADC3, wired to a SocketCAN
interface. Frames the controller sends go onto the interface; frames on the
interface go into its receive buffers. The firmware's UART output appears on
stdout, each line prefixed `[csn] `.

The thermistors' temperatures arrive as UDP datagrams on 127.0.0.1, from
whatever plays the physics: `T <t1> <t2> <t3> <t4>` in °C, and
`F <n> open|short|ok` to break a sensor (1023 or 0 counts) or mend it. Until
the first `T` every sensor reads 25 °C.

It runs in real time: each millisecond of wall clock runs one millisecond of
CPU cycles, then polls the sockets. If the host falls more than 50 ms behind,
the lost time is dropped rather than caught up in a burst, and counted as a
"late" event; the count is printed every ten seconds. Linux only, because of
SocketCAN.

It was written for [btms-ecu](https://github.com/TheModelStudent/btms-ecu),
whose cell sensor node is the firmware it runs; the wiring is that board's.

## Used in btms-ecu

[btms-ecu](https://github.com/TheModelStudent/btms-ecu) is a battery thermal
management ECU that runs in Renode on a virtual CAN bus. Its cell sensor node, an
ATmega328P that reads four NTC thermistors and sends their temperatures every 100 ms,
runs here: `avrcore-node` with the node's firmware (`node/csn` in btms-ecu, plain C
and avr-gcc), started by btms-ecu's `sim/run_vehicle.sh` and fed by its plant model
over UDP. The ADC, SPI and MCP2515 models were written for that board, and its tests
(`tests/vehicle/test_node.py`, scenarios S02 and S03) are the node's acceptance tests:
`0x120` exactly every 100 ms, temperatures within 1 °C of the plant, a broken sensor
reported, a silent node noticed by the ECU within 500 ms.

## The demo firmware

`firmware/demo.c` is the source. If you have `avr-gcc`, build it yourself,
that's the more interesting test since it puts real compiler output through
the emulator:

```sh
avr-gcc -mmcu=atmega328p -DF_CPU=16000000UL -Os -o demo.elf demo.c
avr-objcopy -O ihex -R .eeprom demo.elf demo.hex
```

`demo.hex` is checked in so the demo works without a toolchain. It was built
by `make_demo.py`, a small assembler covering just the instructions this one
program needs.

## Ideas for later

Differential testing against simavr, stepping both and comparing state after
every instruction, would catch anything my own tests agree with me about. A
WebAssembly build would make the demo something you can click on. Timer2 and
TWI are the obvious next peripherals, and a sleeping CPU could skip ahead to
the next timer event instead of stepping through every cycle.

## License

MIT, see [LICENSE](LICENSE).
