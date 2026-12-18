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
