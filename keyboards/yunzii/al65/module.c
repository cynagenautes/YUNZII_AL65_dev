// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * The wireless module (made by i-chip, Bluetooth and 2.4 GHz), on USART1 at
 * 460800 baud. Its protocol is not published; what is here comes from the
 * vendor firmware (keyboards/smart_kb16/smart_ble.c) and from logging the
 * UART (issue #16). Frames are 55 <length> <payload> both ways.
 *
 * Keyboard -> module:
 *   00 x60                     wake up (before any command after a pause)
 *   00 x5                      keep-alive while connected and idle
 *   55 14 00 <mode> "YUNZII AL65 BT<mode>" 00 00 00   start, sent twice
 *   55 03 00 <mode> 01         pair with a new host, sent twice
 *   55 02 00 00                stop
 *   55 09 01 <8-byte keyboard report>        6KRO
 *   55 12 06 <mods> <key bits 0x00-0x7F>     NKRO
 *   55 06 02 <buttons x y v h>               mouse
 *   55 03 <report id> <usage, LE>            system / consumer
 *   55 02 09 <percent>                       battery level
 * Module -> keyboard:
 *   55 03 00 <mode> <0: connected>
 *   55 03 01 <mode> <host LEDs>
 *   55 03 02 04 <AA: the PC sleeps, BB: awake>   2.4 GHz only
 * <mode> is 1-3 for the Bluetooth hosts, 4 for 2.4 GHz.
 *
 * The vendor firmware waited in place after every frame (8 ms on Bluetooth,
 * 2 ms on 2.4 GHz, 350 ms after a wake-up) and so stopped the main loop
 * (issue #6). Here frames go into a queue that module_task() sends at the
 * same pace. A change of connection state, or a new command, drops the
 * reports still queued: they were meant for the previous link (issue #20).
 */

#include "module.h"
#include <string.h>
#include "uart.h"
#include "timer.h"
#include "wait.h"

#define MODULE_BAUD 460800

#define WAKE_UP_BYTES 60
#define KEEP_ALIVE_BYTES 5
#define POWER_ON_MS 350    // wake-up bytes to start / pair
#define COMMAND_GAP_MS 10  // after each copy of start / pair
#define STOP_SETTLE_MS 120 // wake-up bytes to stop
#define REPORT_GAP_BT_MS 8
#define REPORT_GAP_24G_MS 2

#define FRAME_SYNC 0x55
#define NKRO_FRAME_BYTES 0x12 // report ID, mods, key bits 0x00-0x7F
#define FIRST_6KRO_USAGE 0x78 // the hosts' NKRO report stops at 0x77

/* ---- Sending ---- */

typedef struct {
    uint8_t zeros;    // run of 0x00 sent first
    uint8_t len;      // then these bytes
    uint16_t delay_ms; // then nothing for this long
    bool    report;   // a HID report (dropped on a change of link)
    uint8_t data[22];
} tx_entry_t;

#define TX_QUEUE_LEN 16
static tx_entry_t tx_queue[TX_QUEUE_LEN];
static uint8_t    tx_head, tx_count;
static uint32_t   tx_pause_from; // the last entry went out then
static uint16_t   tx_pause_ms;   // and asked for this pause

static uint8_t mode = MODULE_BT1;
static bool    connected;
static uint8_t host_leds;
static bool    host_suspended;

/* The keys from 0x78 up last sent in a 6KRO frame next to NKRO */
static uint8_t high_keys[KEYBOARD_REPORT_KEYS];
static report_mouse_t last_mouse;

static void tx_task(void) {
    while (tx_count && timer_elapsed32(tx_pause_from) >= tx_pause_ms) {
        tx_entry_t *e = &tx_queue[tx_head];
        for (uint8_t i = 0; i < e->zeros; i++) {
            uart_write(0x00);
        }
        if (e->len) {
            uart_transmit(e->data, e->len);
        }
        tx_pause_from = timer_read32();
        tx_pause_ms   = e->delay_ms;
        tx_head       = (tx_head + 1) % TX_QUEUE_LEN;
        tx_count--;
    }
}

static void tx_push(const tx_entry_t *e) {
    while (tx_count == TX_QUEUE_LEN) { // full: wait for the oldest to go
        tx_task();
        if (tx_count == TX_QUEUE_LEN) {
            wait_ms(1);
        }
    }
    tx_queue[(tx_head + tx_count) % TX_QUEUE_LEN] = *e;
    tx_count++;
    tx_task();
}

static void forget_sent_reports(void) {
    memset(high_keys, 0, sizeof(high_keys));
    memset(&last_mouse, 0, sizeof(last_mouse));
}

/* Drop the reports not sent yet; commands stay. */
static void drop_reports(void) {
    uint8_t kept = 0;
    for (uint8_t i = 0; i < tx_count; i++) {
        tx_entry_t *e = &tx_queue[(tx_head + i) % TX_QUEUE_LEN];
        if (!e->report) {
            tx_queue[(tx_head + kept) % TX_QUEUE_LEN] = *e;
            kept++;
        }
    }
    tx_count = kept;
    forget_sent_reports();
}

static void push_wake_up(uint16_t delay_ms) {
    tx_push(&(tx_entry_t){.zeros = WAKE_UP_BYTES, .delay_ms = delay_ms});
}

static void push_frame(const uint8_t *frame, uint8_t len, uint16_t delay_ms, bool report) {
    tx_entry_t e = {.len = len, .delay_ms = delay_ms, .report = report};
    memcpy(e.data, frame, len);
    tx_push(&e);
}

static void push_report(const uint8_t *frame, uint8_t len) {
    push_frame(frame, len, mode == MODULE_24G ? REPORT_GAP_24G_MS : REPORT_GAP_BT_MS, true);
}

static void set_connected(bool now) {
    if (connected != now) {
        connected = now;
        drop_reports();
        module_connection_changed(now);
    }
}

__attribute__((weak)) void module_connection_changed(bool now) {}

static uint8_t valid_mode(uint8_t m) {
    return m >= MODULE_BT1 && m <= MODULE_24G ? m : MODULE_BT1;
}

/* A new command: what was queued for the old link goes, and so does the
 * link until the module reports it again. */
static void new_command(uint8_t new_mode) {
    mode = new_mode;
    set_connected(false);
    drop_reports();
    host_suspended = false;
}

void module_init(void) {
    uart_init(MODULE_BAUD);
}

void module_start(uint8_t m) {
    new_command(valid_mode(m));
    static const char name[] = "YUNZII AL65 BT";
    uint8_t           cmd[22] = {FRAME_SYNC, 20, 0x00, mode};
    memcpy(&cmd[4], name, sizeof(name) - 1);
    cmd[4 + sizeof(name) - 1] = '0' + mode;
    push_wake_up(POWER_ON_MS);
    push_frame(cmd, sizeof(cmd), COMMAND_GAP_MS, false);
    push_frame(cmd, sizeof(cmd), COMMAND_GAP_MS, false);
}

void module_pair(uint8_t m) {
    new_command(valid_mode(m));
    const uint8_t cmd[] = {FRAME_SYNC, 0x03, 0x00, mode, 0x01};
    push_wake_up(POWER_ON_MS);
    push_frame(cmd, sizeof(cmd), COMMAND_GAP_MS, false);
    push_frame(cmd, sizeof(cmd), COMMAND_GAP_MS, false);
}

void module_stop(void) {
    new_command(mode);
    const uint8_t cmd[] = {FRAME_SYNC, 0x02, 0x00, 0x00};
    push_wake_up(STOP_SETTLE_MS);
    push_frame(cmd, sizeof(cmd), 0, false);
}

void module_keepalive(void) {
    tx_push(&(tx_entry_t){.zeros = KEEP_ALIVE_BYTES});
}

/* ---- Reports ---- */

void module_send_keyboard(const report_keyboard_t *r) {
    if (!connected) return;
    uint8_t f[3 + KEYBOARD_REPORT_SIZE] = {FRAME_SYNC, 0x09, 0x01, r->mods, r->reserved};
    memcpy(&f[5], r->keys, KEYBOARD_REPORT_KEYS);
    push_report(f, sizeof(f));
}

/* The hosts' NKRO report (2.4G dongle 056D:C077 and Bluetooth 28E9:2000,
 * read on Windows) only covers usages 0x00-0x77, so the module's NKRO frame
 * stops at 0x7F. Keys from 0x78 up go in a 6KRO frame next to it, without
 * modifiers so the two frames never disagree on them. A longer NKRO frame
 * makes the dongle drop every key. */
static void send_high_keys(const report_nkro_t *r) {
    report_keyboard_t high = {0};
    uint8_t           n    = 0;
    for (uint16_t usage = FIRST_6KRO_USAGE; usage < NKRO_REPORT_BITS * 8 && n < KEYBOARD_REPORT_KEYS; usage++) {
        if (r->bits[usage / 8] & (1 << (usage % 8))) {
            high.keys[n++] = usage;
        }
    }
    if (memcmp(high.keys, high_keys, sizeof(high_keys)) != 0) {
        memcpy(high_keys, high.keys, sizeof(high_keys));
        module_send_keyboard(&high);
    }
}

void module_send_nkro(const report_nkro_t *r) {
    if (!connected) return;
    uint8_t f[2 + NKRO_FRAME_BYTES] = {FRAME_SYNC, NKRO_FRAME_BYTES, r->report_id, r->mods};
    memcpy(&f[4], r->bits, NKRO_FRAME_BYTES - 2);
    push_report(f, sizeof(f));
    send_high_keys(r);
}

void module_send_mouse(const report_mouse_t *r) {
    if (!connected) return;
    /* As QMK's has_mouse_report_changed(): new buttons, or any movement */
    bool moving = r->x || r->y || r->v || r->h;
    if (!moving && r->buttons == last_mouse.buttons) return;
    last_mouse = *r;
    const uint8_t f[] = {FRAME_SYNC, 0x06, 0x02, r->buttons, (uint8_t)r->x, (uint8_t)r->y, (uint8_t)r->v, (uint8_t)r->h};
    push_report(f, sizeof(f));
}

void module_send_extra(uint8_t report_id, uint16_t usage) {
    if (!connected) return;
    const uint8_t f[] = {FRAME_SYNC, 0x03, report_id, usage & 0xFF, usage >> 8};
    push_report(f, sizeof(f));
}

void module_send_battery(uint8_t percent) {
    if (!connected) return;
    const uint8_t f[] = {FRAME_SYNC, 0x02, 0x09, percent};
    push_frame(f, sizeof(f), COMMAND_GAP_MS, false);
}

/* ---- Receiving ---- */

static void received(const uint8_t *p, uint8_t len) {
    if (len != 3 || p[1] != mode) {
        return; // not a status of the current mode
    }
    switch (p[0]) {
        case 0x00:
            set_connected(p[2] == 0);
            break;
        case 0x01:
            host_leds = p[2];
            break;
        case 0x02:
            if (mode == MODULE_24G) {
                if (p[2] == 0xAA) host_suspended = true;
                if (p[2] == 0xBB) host_suspended = false;
            }
            break;
    }
}

static void rx_task(void) {
    static uint8_t frame[0x20];
    static uint8_t len, got;
    static enum { WAIT_SYNC, WAIT_LEN, PAYLOAD } state = WAIT_SYNC;

    while (uart_available()) {
        uint8_t c = uart_read();
        switch (state) {
            case WAIT_SYNC:
                if (c == FRAME_SYNC) state = WAIT_LEN;
                break;
            case WAIT_LEN:
                if (c == FRAME_SYNC) break; // 55 55: still waiting for the length
                if (c >= 2 && c <= sizeof(frame)) {
                    len   = c;
                    got   = 0;
                    state = PAYLOAD;
                } else {
                    state = WAIT_SYNC;
                }
                break;
            case PAYLOAD:
                frame[got++] = c;
                if (got == len) {
                    received(frame, len);
                    state = WAIT_SYNC;
                }
                break;
        }
    }
}

void module_task(void) {
    rx_task();
    tx_task();
}

bool module_is_connected(void) {
    return connected;
}

uint8_t module_host_leds(void) {
    return host_leds;
}

bool module_host_suspended(void) {
    return host_suspended;
}
