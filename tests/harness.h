/* Minimal check macros. Each suite is its own binary and ctest runs them. */
#ifndef AVRCORE_TEST_HARNESS_H
#define AVRCORE_TEST_HARNESS_H

#include <stdio.h>
#include <stdlib.h>

#include "avrcore/avr.h"
#include "avrcore/decode.h"

static int checks;
static int failures;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { \
        failures++; \
        (void)printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
    } \
} while (0)

#define CHECK_EQ(got, want) do { \
    const long g_ = (long)(got), w_ = (long)(want); \
    checks++; \
    if (g_ != w_) { \
        failures++; \
        (void)printf("  FAIL %s:%d: %s == %ld, want %ld\n", \
                     __FILE__, __LINE__, #got, g_, w_); \
    } \
} while (0)

#define TEST_MAIN_END() do { \
    (void)printf("%s: %d checks, %d failed\n", __FILE__, checks, failures); \
    return failures == 0 ? EXIT_SUCCESS : EXIT_FAILURE; \
} while (0)

/* Drop a short program at word 0 and reset. Inline so the suites that don't
 * use it don't trip -Wunused-function. */
static inline void load_words(avr_t *a, const uint16_t *words, size_t n)
{
    (void)avr_init(a);
    for (size_t i = 0; i < n; i++) {
        a->flash[i] = words[i];
    }
    (void)avr_reset(a);
}

#endif
