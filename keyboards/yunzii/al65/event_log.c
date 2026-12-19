// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#include "al65.h"
#include "event_log.h"

#ifdef AL65_EVENT_LOG

#    include "print.h"
#    include "usb_main.h"

#    define LOG_ENTRIES 128
#    define LINE_MS 15 // between printed lines, so that the console keeps up

typedef struct {
    uint32_t ms, rtc;
    uint8_t  ev, a, b, c;
} entry_t;

static entry_t  entries[LOG_ENTRIES];
static uint16_t next, count;
static uint32_t lost;

/* After STOP mode the RTC registers must be synchronised again (RSF)
 * before they are read. */
static uint32_t rtc_seconds(void) {
    RTC->CRL &= ~RTC_CRL_RSF;
    for (uint32_t n = 0; !(RTC->CRL & RTC_CRL_RSF) && n < 20000; n++) {
    }
    uint16_t high, low;
    do {
        high = RTC->CNTH;
        low  = RTC->CNTL;
    } while (high != RTC->CNTH);
    return (uint32_t)high << 16 | low;
}

void al65_log(uint8_t ev, uint8_t a, uint8_t b, uint8_t c) {
    entries[next] = (entry_t){.ms = timer_read32(), .rtc = rtc_seconds(), .ev = ev, .a = a, .b = b, .c = c};
    next          = (next + 1) % LOG_ENTRIES;
    if (count < LOG_ENTRIES) {
        count++;
    } else {
        lost++;
    }
}

static bool     dump_requested, dumping;
static uint16_t dump_index;

void al65_log_request_dump(void) {
    dump_requested = true;
}

static const char *const names[] = {"?", "BOOT", "SLEEP", "WAKE", "RX", "CMD", "LINK", "NUDGE", "GRACE", "KEYS", "USB"};

/* One line per call, LINE_MS apart */
void al65_log_task(void) {
    static uint32_t last_line;
    if (dump_requested && !dumping && USB_DRIVER.state == USB_ACTIVE) {
        dump_requested = false;
        dumping        = true;
        dump_index     = 0;
        last_line      = timer_read32();
        uprintf("log: %u entries, %lu older ones lost\n", count, lost);
        return;
    }
    if (!dumping || timer_elapsed32(last_line) < LINE_MS) {
        return;
    }
    last_line = timer_read32();
    if (dump_index >= count) {
        uprintf("log: end\n");
        dumping = false;
        count   = 0;
        lost    = 0;
        return;
    }
    const entry_t *e = &entries[(next + LOG_ENTRIES - count + dump_index) % LOG_ENTRIES];
    uprintf("log %3u ms=%lu rtc=%lu %s %02X %02X %02X\n", dump_index, e->ms, e->rtc, e->ev < ARRAY_SIZE(names) ? names[e->ev] : "?", e->a, e->b, e->c);
    dump_index++;
}

#endif
