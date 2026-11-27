# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/); versions are `MAJOR.MINOR.PATCH`.

## [Unreleased]

## [0.2.0] - 2026-11-15

A board on a CAN bus: what the cell sensor node of
[btms-ecu](https://github.com/TheModelStudent/btms-ecu) needs.

### Added

- SPI, master mode: transfer timing by `SPR1:0` and `SPI2X`, `SPIF` and its two-step
  clear, `WCOL`, the interrupt. `avr_spi_on_transfer()` attaches the device on the other
  end. `tests/test_spi.c`.
- ADC, single conversions: 13 ADC clocks (25 for the first after `ADEN`) at the
  `ADPS2:0` clock, `ADLAR`, `ADIF`, the bandgap and ground channels, the `ADCL`/`ADCH`
  lock. `avr_adc_on_sample()` supplies the pin readings. `tests/test_adc.c`.
- `src/devices/mcp2515.c`: an MCP2515 CAN controller behind the SPI port, in its own
  library `avrcore_devices`. `tests/test_mcp2515.c`.
- `avrcore-node` (Linux): an ATmega328P with an MCP2515 and four thermistors on a
  SocketCAN interface, paced to real time, temperatures over UDP.
- Bit names for `SPCR`, `SPSR`, `ADCSRA` and `ADMUX` in `atmega328p.h`.

### Not modelled

- SPI slave mode; ADC auto-triggering, free running and the reference voltage. The
  README lists what the MCP2515 model leaves out.

### Documentation

- README: "Used in btms-ecu", the board `avrcore-node` plays for the ECU's cell sensor
  node.

## [0.1.0]

The CPU with every ATmega328P instruction and its cycle count, all 26 interrupt vectors,
Timer0 and Timer1, USART0, GPIO, the EEPROM, the Intel HEX loader, the disassembler and
`avrcore-run`.
