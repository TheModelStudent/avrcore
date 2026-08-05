/* Intel HEX loader. Host-side: uses stdio, unlike anything under src/core. */
#ifndef AVRCORE_IHEX_H
#define AVRCORE_IHEX_H

#include "avrcore/avr.h"

typedef struct {
    unsigned long line;   /* line the error was on, 0 if none */
    const char   *reason; /* NULL on success */
    uint32_t      lowest;
    uint32_t      highest;
} ihex_status_t;

/* Load every data record into flash. Segment and linear address records are
 * honoured; anything past the end of flash is an error. */
avr_result_t ihex_load_file(avr_t *avr, const char *path, ihex_status_t *status);

#endif /* AVRCORE_IHEX_H */
