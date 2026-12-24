// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "report.h"

/* The wireless module (Bluetooth and 2.4 GHz) behind USART1, see module.c. */

enum module_mode {
    MODULE_BT1 = 1, // Bluetooth host 1..3
    MODULE_BT2,
    MODULE_BT3,
    MODULE_24G, // 2.4 GHz dongle
};

void module_init(void);

/* Commands. Each wakes the module up first and drops the reports not sent
 * yet. start and pair also make mode the one whose status is listened to. */
void module_start(uint8_t mode); // connect to the host of that mode
void module_pair(uint8_t mode);  // pair with a new host on that mode
void module_stop(void);          // off (USB position)
void module_keepalive(void);     // short run of wake-up bytes while idle

/* Sends what is due. True once everything queued went out and the module had
 * its pause after it: before sleeping, call it until then. */
bool module_flushed(void);
/* After the keyboard slept with the module left on: wake the module up and
 * restart it on the current mode before the next report. */
void module_wake_before_next_report(void);

/* Reports, sent only while connected, in order, spaced by the module's pace
 * (8 ms on Bluetooth, 2 ms on 2.4 GHz). */
void module_send_keyboard(const report_keyboard_t *report);
void module_send_nkro(const report_nkro_t *report);
void module_send_mouse(const report_mouse_t *report);
void module_send_extra(uint8_t report_id, uint16_t usage);
void module_send_battery(uint8_t percent);

/* Sends what is due and reads what the module sent. Call it often. */
void module_task(void);

/* What the module reported for the current mode. */
bool    module_is_connected(void);
uint8_t module_host_leds(void);      // the host's Num/Caps/Scroll Lock
bool    module_host_suspended(void); // 2.4 GHz: the PC sleeps

/* Called by module_task() when the connection state changes. */
void module_connection_changed(bool connected);

/* The relay for updating the module's firmware from the vendor's tool, as
 * the vendor firmware does it (issue #8): the tool's raw HID packets that
 * start with 0x0A go to the module in a 55 40 frame, and the module's
 * answers (55 <len> 0A ...) come back as raw HID packets. */
#define MODULE_RELAY_PACKET 64
/* A packet from the tool: true when it was one for the module (and sent). */
bool module_relay_to_module(const uint8_t *packet);
/* Called by module_task() with an answer of the module (its payload). */
void module_relay_from_module(const uint8_t *payload, uint8_t len);
/* The raw HID packet the vendor firmware made of an answer. */
void module_relay_packet(const uint8_t *payload, uint8_t len, uint8_t *packet);
