// Copyright 2026
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Output format (one item per line, each at most FLASH_DUMP_MAX_LINE bytes):
//
//   #BEGIN AL65DUMP 1
//   #OBR 00000000            FLASH->OBR   (bit 1 = read protection active)
//   #WRPR FFFFFFFF           FLASH->WRPR  (a 0 bit = those pages write-protected)
//   #FSIZE 0080              flash size register, in KB
//   #IDCODE 20036410         DBGMCU->IDCODE (may read 0 without a debugger)
//   #R B 08000000 2000 1234ABCD   region tag, address, length, CRC-32 (zlib)
//   !B0000:0011223344556677:CS    8 bytes at that offset of region B
//   ...
//   #END
//
// The whole cycle repeats every FLASH_DUMP_CYCLE_PAUSE_MS, so lines lost while
// no console was listening are filled in by a later cycle (dump2bin.py merges
// any number of cycles and logs).

#include "flash_dump.h"

#ifdef FLASH_DUMP_HOST
/* Host test: the test file maps these to its own buffers. */
const uint8_t *flash_dump_host_ptr(uint32_t addr);
uint32_t       flash_dump_host_reg(uint32_t addr);
void           flash_dump_host_puts(const char *s);
#    define FD_PTR(a) flash_dump_host_ptr(a)
#    define FD_REG32(a) flash_dump_host_reg(a)
#    define FD_REG16(a) ((uint16_t)flash_dump_host_reg(a))
#    define FD_PUTS(s) flash_dump_host_puts(s)
#else
#    include "print.h"
#    define FD_PTR(a) ((const uint8_t *)(uintptr_t)(a))
#    define FD_REG32(a) (*(const volatile uint32_t *)(uintptr_t)(a))
#    define FD_REG16(a) (*(const volatile uint16_t *)(uintptr_t)(a))
#    define FD_PUTS(s) xprintf("%s", (s))
#endif

#ifndef FLASH_DUMP_START_DELAY_MS
#    define FLASH_DUMP_START_DELAY_MS 5000 /* let USB enumerate first */
#endif
#ifndef FLASH_DUMP_LINE_INTERVAL_MS
#    define FLASH_DUMP_LINE_INTERVAL_MS 10 /* one line drains in 1-2 ms */
#endif
#ifndef FLASH_DUMP_CYCLE_PAUSE_MS
#    define FLASH_DUMP_CYCLE_PAUSE_MS 3000
#endif

/* STM32F103 addresses (RM0008). */
#define FD_FLASH_OBR 0x4002201CUL
#define FD_FLASH_WRPR 0x40022020UL
#define FD_FLASH_SIZE 0x1FFFF7E0UL
#define FD_DBGMCU_IDCODE 0xE0042000UL

#define FD_BYTES_PER_LINE 8

typedef struct {
    char     tag;
    uint32_t base;
    uint16_t len;
} fd_region_t;

static const fd_region_t regions[] = {
    {'B', 0x08000000UL, 0x2000}, /* bootloader: everything below the QMK app */
    {'O', 0x1FFFF800UL, 0x0010}, /* option bytes */
};
#define FD_REGION_COUNT (sizeof(regions) / sizeof(regions[0]))

static const char hexdig[] = "0123456789ABCDEF";

static char *put_hex(char *o, uint32_t v, uint8_t digits) {
    for (int8_t i = digits - 1; i >= 0; i--) {
        *o++ = hexdig[(v >> (4 * i)) & 0xF];
    }
    return o;
}

static char *put_str(char *o, const char *s) {
    while (*s) *o++ = *s++;
    return o;
}

uint32_t flash_dump_crc32(const uint8_t *p, size_t len) {
    uint32_t crc = 0xFFFFFFFFUL;
    while (len--) {
        crc ^= *p++;
        for (uint8_t k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1UL)));
        }
    }
    return ~crc;
}

size_t flash_dump_format_data(char *buf, char tag, uint16_t off, const uint8_t *p) {
    char   *o   = buf;
    uint8_t sum = (uint8_t)tag + (uint8_t)(off >> 8) + (uint8_t)off;
    *o++        = '!';
    *o++        = tag;
    o           = put_hex(o, off, 4);
    *o++        = ':';
    for (uint8_t i = 0; i < FD_BYTES_PER_LINE; i++) {
        o = put_hex(o, p[i], 2);
        sum += p[i];
    }
    *o++ = ':';
    o    = put_hex(o, (uint8_t)(0x100 - sum), 2);
    *o++ = '\n';
    *o   = '\0';
    return (size_t)(o - buf);
}

static size_t format_reg(char *buf, const char *name, uint32_t v, uint8_t digits) {
    char *o = put_str(buf, name);
    o       = put_hex(o, v, digits);
    *o++    = '\n';
    *o      = '\0';
    return (size_t)(o - buf);
}

/* "#R B 08000000 2000 1234ABCD\n" */
static size_t format_region(char *buf, const fd_region_t *r) {
    char *o = put_str(buf, "#R ");
    *o++    = r->tag;
    *o++    = ' ';
    o       = put_hex(o, r->base, 8);
    *o++    = ' ';
    o       = put_hex(o, r->len, 4);
    *o++    = ' ';
    o       = put_hex(o, flash_dump_crc32(FD_PTR(r->base), r->len), 8);
    *o++    = '\n';
    *o      = '\0';
    return (size_t)(o - buf);
}

enum {
    ST_BEGIN,
    ST_OBR,
    ST_WRPR,
    ST_FSIZE,
    ST_IDCODE,
    ST_REGION_HEADER,
    ST_REGION_DATA,
    ST_END,
    ST_PAUSE,
};

static uint8_t  state       = ST_BEGIN;
static uint8_t  region      = 0;
static uint16_t offset      = 0;
static uint32_t next_due_ms = FLASH_DUMP_START_DELAY_MS;

void flash_dump_task(uint32_t now_ms) {
    if ((int32_t)(now_ms - next_due_ms) < 0) {
        return;
    }

    char                 line[FLASH_DUMP_MAX_LINE + 1];
    const fd_region_t   *r     = &regions[region];
    uint32_t             delay = FLASH_DUMP_LINE_INTERVAL_MS;
    line[0]                    = '\0';

    switch (state) {
        case ST_BEGIN:
            put_str(line, "#BEGIN AL65DUMP 1\n")[0] = '\0';
            state                                   = ST_OBR;
            break;
        case ST_OBR:
            format_reg(line, "#OBR ", FD_REG32(FD_FLASH_OBR), 8);
            state = ST_WRPR;
            break;
        case ST_WRPR:
            format_reg(line, "#WRPR ", FD_REG32(FD_FLASH_WRPR), 8);
            state = ST_FSIZE;
            break;
        case ST_FSIZE:
            format_reg(line, "#FSIZE ", FD_REG16(FD_FLASH_SIZE), 4);
            state = ST_IDCODE;
            break;
        case ST_IDCODE:
            format_reg(line, "#IDCODE ", FD_REG32(FD_DBGMCU_IDCODE), 8);
            region = 0;
            state  = ST_REGION_HEADER;
            break;
        case ST_REGION_HEADER:
            format_region(line, r);
            offset = 0;
            state  = ST_REGION_DATA;
            break;
        case ST_REGION_DATA:
            flash_dump_format_data(line, r->tag, offset, FD_PTR(r->base + offset));
            offset += FD_BYTES_PER_LINE;
            if (offset >= r->len) {
                region++;
                state = (region < FD_REGION_COUNT) ? ST_REGION_HEADER : ST_END;
            }
            break;
        case ST_END:
            put_str(line, "#END\n")[0] = '\0';
            state                      = ST_PAUSE;
            break;
        default: /* ST_PAUSE */
            state = ST_BEGIN;
            delay = FLASH_DUMP_CYCLE_PAUSE_MS;
            break;
    }

    if (line[0] != '\0') {
        FD_PUTS(line);
    }
    next_due_ms = now_ms + delay;
}
