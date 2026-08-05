#include "ihex.h"

#include <stdio.h>
#include <string.h>

#define IHEX_MAX_LINE 600

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') { return c - '0'; }
    if (c >= 'a' && c <= 'f') { return c - 'a' + 10; }
    if (c >= 'A' && c <= 'F') { return c - 'A' + 10; }
    return -1;
}

static int hex_byte(const char *s)
{
    const int hi = hex_nibble(s[0]);
    const int lo = hex_nibble(s[1]);
    return (hi < 0 || lo < 0) ? -1 : ((hi << 4) | lo);
}

static void fail(ihex_status_t *st, unsigned long line, const char *reason)
{
    if (st != NULL) {
        st->line   = line;
        st->reason = reason;
    }
}

avr_result_t ihex_load_file(avr_t *avr, const char *path, ihex_status_t *st)
{
    FILE         *fp;
    char          line[IHEX_MAX_LINE];
    unsigned long lineno  = 0u;
    uint32_t      base    = 0u;
    uint32_t      lowest  = 0xFFFFFFFFu;
    uint32_t      highest = 0u;
    bool          saw_eof = false;

    if (avr == NULL || path == NULL) {
        return AVR_ERR_NULL_ARG;
    }
    if (st != NULL) {
        st->line = 0u; st->reason = NULL; st->lowest = 0u; st->highest = 0u;
    }

    fp = fopen(path, "r");
    if (fp == NULL) {
        fail(st, 0u, "cannot open file");
        return AVR_ERR_BAD_ADDRESS;
    }

    while (fgets(line, (int)sizeof(line), fp) != NULL) {
        uint8_t  data[256];
        size_t   len;
        int      count, addr_hi, addr_lo, type, checksum_field;
        uint32_t sum, addr;

        lineno++;
        len = strlen(line);
        while (len > 0u && (line[len - 1u] == '\n' || line[len - 1u] == '\r')) {
            line[--len] = '\0';
        }
        if (len == 0u) {
            continue;
        }
        if (line[0] != ':') {
            fclose(fp);
            fail(st, lineno, "record does not start with ':'");
            return AVR_ERR_BAD_SIZE;
        }
        if (len < 11u) {
            fclose(fp);
            fail(st, lineno, "record too short");
            return AVR_ERR_BAD_SIZE;
        }

        count   = hex_byte(&line[1]);
        addr_hi = hex_byte(&line[3]);
        addr_lo = hex_byte(&line[5]);
        type    = hex_byte(&line[7]);
        if (count < 0 || addr_hi < 0 || addr_lo < 0 || type < 0) {
            fclose(fp);
            fail(st, lineno, "bad hex digit in header");
            return AVR_ERR_BAD_SIZE;
        }
        if (len != (size_t)(11 + count * 2)) {
            fclose(fp);
            fail(st, lineno, "record length does not match byte count");
            return AVR_ERR_BAD_SIZE;
        }

        sum = (uint32_t)(count + addr_hi + addr_lo + type);
        for (int i = 0; i < count; i++) {
            const int b = hex_byte(&line[9 + i * 2]);
            if (b < 0) {
                fclose(fp);
                fail(st, lineno, "bad hex digit in payload");
                return AVR_ERR_BAD_SIZE;
            }
            data[i] = (uint8_t)b;
            sum += (uint32_t)b;
        }

        checksum_field = hex_byte(&line[9 + count * 2]);
        if (checksum_field < 0) {
            fclose(fp);
            fail(st, lineno, "bad hex digit in checksum");
            return AVR_ERR_BAD_SIZE;
        }
        if (((sum + (uint32_t)checksum_field) & 0xFFu) != 0u) {
            fclose(fp);
            fail(st, lineno, "checksum mismatch");
            return AVR_ERR_BAD_SIZE;
        }

        addr = base + (uint32_t)((addr_hi << 8) | addr_lo);

        switch (type) {
        case 0x00: {
            avr_result_t res;
            if (count == 0) {
                break;
            }
            /* avr_load_flash needs an even address and length; an odd data
             * record is legal HEX but never emitted by avr-objcopy for
             * program memory, so treat it as an error rather than guess. */
            if ((addr & 1u) != 0u || (count & 1) != 0) {
                fclose(fp);
                fail(st, lineno, "odd address or length in program record");
                return AVR_ERR_BAD_SIZE;
            }
            res = avr_load_flash(avr, addr, data, (size_t)count);
            if (res != AVR_OK) {
                fclose(fp);
                fail(st, lineno, "record does not fit in flash");
                return res;
            }
            if (addr < lowest) { lowest = addr; }
            if (addr + (uint32_t)count > highest) { highest = addr + (uint32_t)count; }
            break;
        }
        case 0x01:
            saw_eof = true;
            break;
        case 0x04:
            base = ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16);
            break;
        default:
            /* Start-address and segment records don't carry program data, and
             * avr-objcopy doesn't emit them for a part this size anyway. */
            break;
        }

        if (saw_eof) {
            break;
        }
    }

    fclose(fp);

    if (!saw_eof) {
        fail(st, lineno, "no end-of-file record");
        return AVR_ERR_BAD_SIZE;
    }
    if (st != NULL) {
        st->lowest  = (lowest == 0xFFFFFFFFu) ? 0u : lowest;
        st->highest = highest;
    }
    return AVR_OK;
}
