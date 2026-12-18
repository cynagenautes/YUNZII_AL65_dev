// Copyright 2026
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Read-only dump of the vendor bootloader (0x08000000-0x08001FFF) and the
// option bytes over the QMK console. Nothing here writes to flash.
#pragma once

#include <stddef.h>
#include <stdint.h>

/* Longest line this module prints, newline included. The ChibiOS console
 * queues output in a 32-byte ring buffer (31 usable bytes) and drops what
 * does not fit, so every line has to fit in it on its own. */
#define FLASH_DUMP_MAX_LINE 31

/* Called from housekeeping with the current time in ms: prints at most one
 * line per call, then the next one FLASH_DUMP_LINE_INTERVAL_MS later. */
void flash_dump_task(uint32_t now_ms);

/* Building blocks, exposed for the host test. */
uint32_t flash_dump_crc32(const uint8_t *p, size_t len);
/* "!B0000:0011223344556677:CS\n": tag, offset in the region, 8 bytes, and a
 * checksum byte that makes tag + offset bytes + data bytes sum to 0 mod 256. */
size_t flash_dump_format_data(char *buf, char tag, uint16_t off, const uint8_t *p);
