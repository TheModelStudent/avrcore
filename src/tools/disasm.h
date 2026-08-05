#ifndef AVRCORE_DISASM_H
#define AVRCORE_DISASM_H

#include <stddef.h>

#include "avrcore/decode.h"

/* Format one decoded instruction into buf. `pc` is the word address of the
 * instruction itself, needed to resolve relative branches into absolute
 * targets. Always NUL-terminates. Returns buf. */
char *avr_disasm(char *buf, size_t size, const avr_insn_t *insn, uint16_t pc);

#endif /* AVRCORE_DISASM_H */
