// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Probe build only (-DAL65_EVENT_LOG, with CONSOLE_ENABLE=yes): what the
 * sleep code, the link and the wireless module did, kept in RAM (it stays
 * through STOP mode) and printed to the QMK console on AL_BATT (Fn+RCtrl)
 * once a USB cable is in. Each entry has the ms timer (stopped in STOP
 * mode) and the RTC counter in seconds (runs in STOP mode; reset when the
 * first-level sleep arms its alarm). Without AL65_EVENT_LOG it all
 * compiles to nothing.
 */

#pragma once

#include <stdint.h>

enum al65_event {
    EV_BOOT = 1,
    EV_SLEEP, // a: 1 first level, 2 second level; b: cause (enum al65_sleep_cause)
    EV_WAKE,  // a: level; b: 1 a key; c: bit0 USB power, bit1 RTC alarm, bit2 switch on BT, bit3 switch on 2.4G
    EV_RX,    // a b c: the module's status frame (55 03 a b c)
    EV_CMD,   // a: 1 start, 2 pair, 3 stop; b: mode
    EV_LINK,  // a: 0 off, 1 connecting, 2 pairing, 3 connected; b: switch mode
    EV_NUDGE, // the mouse moved one step and back to wake the PC
    EV_GRACE, // "PC asleep" ignored while the PC gets time to wake
    EV_KEYS,  // a: 1 a key or mod down, 0 none; b: 1 sent, 0 dropped (no link)
    EV_USB,   // a: USB_DRIVER.state
};

enum al65_sleep_cause {
    CAUSE_IDLE = 1,
    CAUSE_PC_ASLEEP,
    CAUSE_RTC,
    CAUSE_CONNECT_TIMEOUT,
    CAUSE_PAIR_TIMEOUT,
    CAUSE_BATTERY,
};

#ifdef AL65_EVENT_LOG
void al65_log(uint8_t ev, uint8_t a, uint8_t b, uint8_t c);
void al65_log_request_dump(void);
void al65_log_task(void);
#    define AL65_LOG(ev, a, b, c) al65_log((ev), (a), (b), (c))
#else
#    define AL65_LOG(ev, a, b, c) ((void)0)
#    define al65_log_request_dump() ((void)0)
#    define al65_log_task() ((void)0)
#endif
