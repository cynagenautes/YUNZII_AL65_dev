// Copyright 2026
// SPDX-License-Identifier: GPL-2.0-or-later
//
// What is printed (one item per line, every line at most 31 bytes), repeated
// every few seconds so a console opened late still sees all of it:
//
//   #BEGIN MCUID 1
//   CPUID 412FC231 r2p1  SCB->CPUID; Cortex-M3 r1p1 on STM32F103, r2p1 on
//                        the GD32/APM32/CKS32 clones
//   SELFTEST ok          probing works: a read of 0x60000000 (no memory
//                        there on these parts) was caught as a bus fault
//   IDCODE 21040414      DBGMCU->IDCODE (DEV_ID in the low 12 bits)
//   DENSITY FFFF0080     word at 0x1FFFF7E0: flash KB in the low half; GD32
//                        puts the SRAM KB in the high half
//   UID0..2 ...          unique ID (identifies this one chip: do not post it)
//   FMC_PID ...          0x40022100: product ID register on GD32F30x,
//                        reserved (reads 0) on STM32F103
//   FMC_WSEN ...         0x400220FC: GD32F30x wait-state enable, reserved on ST
//   ADC_OVS ...          ADC1+0x80: GD32 oversampling control. The vendor's
//                        adc_init() writes 10-bit resolution (0x1000) there;
//                        on STM32F103 it is reserved and stays 0
//   SRAM 00005000        readable SRAM, scanned 1 KB at a time until a fault
//   FLASH 00020000       readable flash, scanned 2 KB at a time
//   SYSMEM 1FFFF000      lowest address of the readable system memory (ROM)
//                        below 0x1FFFF800, scanned 1 KB at a time
//   SYSCRC 12345678      CRC-32 (zlib) of the system memory found above
//   SYSVEC 200001FC      initial SP and reset vector at the start of system
//   SYSRST 1FFFF021      memory (where BOOT0 = 1 starts)
//   ROMTBL JEP 0:20 P410 CoreSight ROM table ID: JEP106 continuation:code
//   ROMREV 0 PID 000B4410 of the chip vendor, part, revision, raw PID3..0
//   SCSPID ...           ARM System Control Space IDs (core revision check)
//   #END
//
// Reads that may hit unimplemented memory go through probe_read32(), which
// masks faults (FAULTMASK + CCR.BFHFNMIGN) so a bus error sets BFSR instead
// of escalating to HardFault. That relies on the core following the ARMv7-M
// rules; if it did not, the probe would lock the core up, so CPUID is printed
// first and the probes run only after it.

#include "mcu_id.h"

#include <stdbool.h>
#include <stddef.h>
#include "ch.h"
#include "hal.h"
#include "print.h"

#ifndef MCU_ID_START_DELAY_MS
#    define MCU_ID_START_DELAY_MS 5000
#endif
#ifndef MCU_ID_LINE_INTERVAL_MS
#    define MCU_ID_LINE_INTERVAL_MS 10
#endif
#ifndef MCU_ID_CYCLE_PAUSE_MS
#    define MCU_ID_CYCLE_PAUSE_MS 3000
#endif

#define BFSR_FAULT_BITS (SCB_CFSR_PRECISERR_Msk | SCB_CFSR_IMPRECISERR_Msk | SCB_CFSR_BFARVALID_Msk)

/* Reads one word; returns false if the read raised a bus fault. */
static bool probe_read32(uint32_t addr, uint32_t *out) {
    uint32_t v;
    bool     fault;

    __disable_fault_irq();
    SCB->CFSR = SCB_CFSR_BUSFAULTSR_Msk; /* write 1 to clear */
    SCB->CCR |= SCB_CCR_BFHFNMIGN_Msk;
    __DSB();
    __ISB();
    v = *(volatile const uint32_t *)(uintptr_t)addr;
    __DSB();
    __ISB();
    fault = (SCB->CFSR & BFSR_FAULT_BITS) != 0;
    SCB->CCR &= ~SCB_CCR_BFHFNMIGN_Msk;
    SCB->CFSR = SCB_CFSR_BUSFAULTSR_Msk;
    __DSB();
    __ISB();
    __enable_fault_irq();

    *out = fault ? 0 : v;
    return !fault;
}

static uint32_t crc32_update(uint32_t crc, uint32_t word) {
    for (uint8_t b = 0; b < 4; b++) {
        crc ^= (word >> (8 * b)) & 0xFF;
        for (uint8_t k = 0; k < 8; k++) {
            crc = (crc >> 1) ^ (0xEDB88320UL & (0UL - (crc & 1UL)));
        }
    }
    return crc;
}

/* Results, gathered once on the first cycle. */
static struct {
    bool     selftest_ok;
    uint32_t sram_size, flash_size;
    uint32_t sys_start, sys_crc, sys_sp, sys_reset;
    bool     sys_found;
} r;

/* Size of the contiguous readable area from base, in step-sized units. */
static uint32_t scan_up(uint32_t base, uint32_t step, uint32_t max) {
    uint32_t v, size = 0;
    while (size < max && probe_read32(base + size, &v)) {
        size += step;
    }
    return size;
}

static void gather(void) {
    uint32_t v;

    r.selftest_ok = !probe_read32(0x60000000UL, &v);
    r.sram_size   = scan_up(0x20000000UL, 0x400, 0x40000);  /* up to 256 KB */
    r.flash_size  = scan_up(0x08000000UL, 0x800, 0x100000); /* up to 1 MB */

    /* System memory ends at the option bytes (0x1FFFF800); find how far down
     * it is readable, 1 KB at a time, as far as 0x1FFF0000. */
    uint32_t start = 0x1FFFF800UL;
    while (start > 0x1FFF0000UL && probe_read32(start - 0x400, &v)) {
        start -= 0x400;
    }
    r.sys_found = start < 0x1FFFF800UL;
    r.sys_start = start;
    uint32_t crc = 0xFFFFFFFFUL;
    for (uint32_t a = start; a < 0x1FFFF800UL; a += 4) {
        probe_read32(a, &v); /* a word that faults counts as 0 */
        crc = crc32_update(crc, v);
    }
    r.sys_crc = ~crc;
    probe_read32(start, &r.sys_sp);
    probe_read32(start + 4, &r.sys_reset);
}

/* ---- formatting ------------------------------------------------------- */

static const char hexdig[] = "0123456789ABCDEF";

static char *put_hex(char *o, uint32_t v, uint8_t digits) {
    for (int8_t i = digits - 1; i >= 0; i--) *o++ = hexdig[(v >> (4 * i)) & 0xF];
    return o;
}
static char *put_str(char *o, const char *s) {
    while (*s) *o++ = *s++;
    return o;
}
static void end_line(char *o) {
    *o++ = '\n';
    *o   = '\0';
}
static void line_reg(char *buf, const char *name, uint32_t v) {
    char *o = put_str(buf, name);
    end_line(put_hex(o, v, 8));
}
static void line_probe(char *buf, const char *name, uint32_t addr) {
    uint32_t v;
    char    *o = put_str(buf, name);
    if (probe_read32(addr, &v)) {
        o = put_hex(o, v, 8);
    } else {
        o = put_str(o, "FAULT");
    }
    end_line(o);
}

/* CoreSight peripheral ID: PID4 at base+0xFD0, PID0..3 at base+0xFE0..0xFEC. */
static bool read_pid(uint32_t base, uint32_t *pid30, uint32_t *pid4) {
    uint32_t b[4], p4;
    for (uint8_t i = 0; i < 4; i++) {
        if (!probe_read32(base + 0xFE0 + 4 * i, &b[i])) return false;
    }
    if (!probe_read32(base + 0xFD0, &p4)) return false;
    *pid30 = (b[3] & 0xFF) << 24 | (b[2] & 0xFF) << 16 | (b[1] & 0xFF) << 8 | (b[0] & 0xFF);
    *pid4  = p4 & 0xFF;
    return true;
}

/* "ROMTBL JEP 0:20 P410\n": JEP106 continuation:identity, part number. */
static void line_jep(char *buf, const char *name, uint32_t base) {
    uint32_t pid, pid4;
    char    *o = put_str(buf, name);
    if (!read_pid(base, &pid, &pid4)) {
        end_line(put_str(o, "FAULT"));
        return;
    }
    uint32_t jep  = ((pid >> 12) & 0x0F) | ((pid >> 16) & 0x07) << 4;
    uint32_t part = pid & 0xFFF;
    o             = put_str(o, "JEP ");
    o             = put_hex(o, pid4 & 0xF, 1);
    *o++          = ':';
    o             = put_hex(o, jep, 2);
    o             = put_str(o, " P");
    end_line(put_hex(o, part, 3));
}
/* "ROMREV 0 PID 000B4410\n": revision, raw PID3..PID0. */
static void line_pid(char *buf, const char *name, uint32_t base) {
    uint32_t pid, pid4;
    char    *o = put_str(buf, name);
    if (!read_pid(base, &pid, &pid4)) {
        end_line(put_str(o, "FAULT"));
        return;
    }
    o = put_hex(o, (pid >> 20) & 0xF, 1);
    o = put_str(o, " PID ");
    end_line(put_hex(o, pid, 8));
}

/* ---- output state machine --------------------------------------------- */

enum {
    L_BEGIN,
    L_CPUID,    /* a plain register read: printed before any probing */
    L_SELFTEST, /* the probes run here, once */
    L_IDCODE,
    L_DENSITY,
    L_UID0,
    L_UID1,
    L_UID2,
    L_FMC_PID,
    L_FMC_WSEN,
    L_ADC_OVS,
    L_SRAM,
    L_FLASH,
    L_SYSMEM,
    L_SYSCRC,
    L_SYSVEC,
    L_SYSRST,
    L_ROMTBL,
    L_ROMREV,
    L_SCSJEP,
    L_SCSPID,
    L_END,
    L_PAUSE,
};

static uint8_t  line_no     = L_BEGIN;
static bool     gathered    = false;
static uint32_t next_due_ms = MCU_ID_START_DELAY_MS;

void mcu_id_task(uint32_t now_ms) {
    if ((int32_t)(now_ms - next_due_ms) < 0) {
        return;
    }
    char     buf[32];
    char    *o     = buf;
    uint32_t delay = MCU_ID_LINE_INTERVAL_MS;
    buf[0]         = '\0';

    switch (line_no) {
        case L_BEGIN:
            end_line(put_str(o, "#BEGIN MCUID 1"));
            break;
        case L_SELFTEST:
            if (!gathered) {
                gather();
                gathered = true;
            }
            /* NOFAULT: faults are not reported, so the scans below are not
             * trustworthy (they stop only at their limits). */
            end_line(put_str(o, r.selftest_ok ? "SELFTEST ok" : "SELFTEST NOFAULT"));
            break;
        case L_CPUID: {
            uint32_t c = SCB->CPUID;
            o          = put_str(o, "CPUID ");
            o          = put_hex(o, c, 8);
            o          = put_str(o, " r");
            o          = put_hex(o, (c >> 20) & 0xF, 1);
            *o++       = 'p';
            end_line(put_hex(o, c & 0xF, 1));
            break;
        }
        case L_IDCODE:
            line_probe(buf, "IDCODE ", 0xE0042000UL);
            break;
        case L_DENSITY:
            line_probe(buf, "DENSITY ", 0x1FFFF7E0UL);
            break;
        case L_UID0:
        case L_UID1:
        case L_UID2: {
            char name[] = "UIDn ";
            name[3]     = (char)('0' + (line_no - L_UID0));
            line_probe(buf, name, 0x1FFFF7E8UL + 4 * (line_no - L_UID0));
            break;
        }
        case L_FMC_PID:
            line_probe(buf, "FMC_PID ", 0x40022100UL);
            break;
        case L_FMC_WSEN:
            line_probe(buf, "FMC_WSEN ", 0x400220FCUL);
            break;
        case L_ADC_OVS:
            line_probe(buf, "ADC_OVS ", 0x40012480UL);
            break;
        case L_SRAM:
            line_reg(buf, "SRAM ", r.sram_size);
            break;
        case L_FLASH:
            line_reg(buf, "FLASH ", r.flash_size);
            break;
        case L_SYSMEM:
            if (r.sys_found) {
                line_reg(buf, "SYSMEM ", r.sys_start);
            } else {
                end_line(put_str(o, "SYSMEM none"));
            }
            break;
        case L_SYSCRC:
            line_reg(buf, "SYSCRC ", r.sys_crc);
            break;
        case L_SYSVEC:
            line_reg(buf, "SYSVEC ", r.sys_sp);
            break;
        case L_SYSRST:
            line_reg(buf, "SYSRST ", r.sys_reset);
            break;
        case L_ROMTBL:
            line_jep(buf, "ROMTBL ", 0xE00FF000UL);
            break;
        case L_ROMREV:
            line_pid(buf, "ROMREV ", 0xE00FF000UL);
            break;
        case L_SCSJEP:
            line_jep(buf, "SCSJEP ", 0xE000E000UL);
            break;
        case L_SCSPID:
            line_pid(buf, "SCSREV ", 0xE000E000UL);
            break;
        case L_END:
            end_line(put_str(o, "#END"));
            break;
        default: /* L_PAUSE */
            delay = MCU_ID_CYCLE_PAUSE_MS;
            break;
    }

    if (buf[0] != '\0') {
        xprintf("%s", buf);
    }
    line_no     = (line_no == L_PAUSE) ? L_BEGIN : line_no + 1;
    next_due_ms = now_ms + delay;
}
