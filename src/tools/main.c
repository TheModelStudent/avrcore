#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "avrcore/avr.h"
#include "avrcore/decode.h"
#include "avrcore/peripherals.h"
#include "disasm.h"
#include "ihex.h"

/* One machine, in .bss: sizeof(avr_t) is ~36 KB and would overflow a default
 * thread stack. */
static avr_t machine;

static void on_usart_tx(void *ctx, uint8_t byte)
{
    (void)ctx;
    (void)fputc((int)byte, stdout);
}

static void usage(const char *argv0)
{
    (void)fprintf(stderr,
        "usage: %s [options] <image.hex>\n"
        "\n"
        "  --cycles N   stop after N cycles (default 16000000, one second at 16 MHz)\n"
        "  --freq HZ    system clock, default 16000000\n"
        "  --trace      print each instruction as it executes\n"
        "  --disasm     disassemble the loaded image and exit\n"
        "  --quiet      suppress the end-of-run summary\n",
        argv0);
}

static void disassemble(const avr_t *a, uint32_t upto)
{
    char     text[64];
    uint32_t pc = 0u;

    while (pc < upto && pc < AVR_FLASH_WORDS) {
        avr_insn_t in;
        const uint16_t w1 = a->flash[pc];
        const uint16_t w2 = (pc + 1u < AVR_FLASH_WORDS) ? a->flash[pc + 1u] : 0u;

        (void)avr_decode(w1, w2, &in);
        (void)printf("%6lx:\t%04x", (unsigned long)(pc * 2u), w1);
        if (in.words == 2u) {
            (void)printf(" %04x", w2);
        } else {
            (void)printf("     ");
        }
        (void)printf("\t%s\n", avr_disasm(text, sizeof(text), &in, (uint16_t)pc));
        pc += in.words;
    }
}

int main(int argc, char **argv)
{
    const char   *path       = NULL;
    uint64_t      max_cycles = 16000000u;
    uint32_t      freq       = 16000000u;
    bool          trace      = false;
    bool          only_disasm = false;
    bool          quiet      = false;
    ihex_status_t status;
    avr_result_t  res;

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--cycles") == 0 && i + 1 < argc) {
            max_cycles = strtoull(argv[++i], NULL, 0);
        } else if (strcmp(argv[i], "--freq") == 0 && i + 1 < argc) {
            freq = (uint32_t)strtoul(argv[++i], NULL, 0);
        } else if (strcmp(argv[i], "--trace") == 0) {
            trace = true;
        } else if (strcmp(argv[i], "--disasm") == 0) {
            only_disasm = true;
        } else if (strcmp(argv[i], "--quiet") == 0) {
            quiet = true;
        } else if (strcmp(argv[i], "--help") == 0) {
            usage(argv[0]);
            return 0;
        } else if (argv[i][0] == '-') {
            (void)fprintf(stderr, "unknown option: %s\n", argv[i]);
            usage(argv[0]);
            return 2;
        } else {
            path = argv[i];
        }
    }

    if (path == NULL) {
        usage(argv[0]);
        return 2;
    }

    (void)avr_init(&machine);
    machine.f_cpu = freq;

    res = ihex_load_file(&machine, path, &status);
    if (res != AVR_OK) {
        (void)fprintf(stderr, "%s: %s", path, status.reason ? status.reason : avr_result_str(res));
        if (status.line > 0u) {
            (void)fprintf(stderr, " (line %lu)", status.line);
        }
        (void)fprintf(stderr, "\n");
        return 1;
    }

    if (only_disasm) {
        disassemble(&machine, status.highest / 2u);
        return 0;
    }

    avr_usart_on_tx(&machine, on_usart_tx, NULL);

    while (machine.cycles < max_cycles) {
        uint8_t used;

        if (trace) {
            avr_insn_t in;
            char       text[64];
            const uint16_t pc = machine.pc;
            (void)avr_decode(machine.flash[pc], machine.flash[(pc + 1u) % AVR_FLASH_WORDS], &in);
            (void)fprintf(stderr, "%08llu  %04x  %s\n", (unsigned long long)machine.cycles,
                          pc * 2u, avr_disasm(text, sizeof(text), &in, pc));
        }

        res = avr_step(&machine, &used);
        if (res != AVR_OK) {
            (void)fflush(stdout);
            (void)fprintf(stderr, "\nstopped at pc=0x%04x: %s\n",
                          machine.pc * 2u, avr_result_str(res));
            return 1;
        }
    }

    (void)fflush(stdout);

    if (!quiet) {
        const avr_warnings_t *w = &machine.warnings;
        (void)fprintf(stderr, "\n--- %llu cycles (%.3f s at %u Hz) ---\n",
                      (unsigned long long)machine.cycles,
                      (double)machine.cycles / (double)freq, freq);
        if (w->oob_reads || w->oob_writes || w->stack_overflow ||
            w->unsupported || w->pc_wrapped || w->illegal_opcode) {
            (void)fprintf(stderr,
                "warnings: oob_read=%u oob_write=%u stack=%u unsupported=%u pc_wrap=%u\n",
                w->oob_reads, w->oob_writes, w->stack_overflow, w->unsupported, w->pc_wrapped);
        }
    }
    return 0;
}
