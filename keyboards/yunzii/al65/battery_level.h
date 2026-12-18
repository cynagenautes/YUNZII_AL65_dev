// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include <stdbool.h>
#include <stdint.h>

/* Battery level and charge state from the B1 reading, as the vendor
 * firmware computes them (keyboards/smart_kb16/mk650/battery.c). No
 * hardware here: battery_monitor.c feeds it, the host tests check it. */

/* The battery reading the thresholds below are in: B1 (ADC channel 9)
 * against the internal reference (channel 17), so the same at any ADC
 * resolution and supply voltage. About the battery voltage in mV. */
uint16_t battery_value(uint16_t adc_b1, uint16_t adc_vref);

/* Percentage of a reading; with USB power, a reading this low (B1 pulled
 * down by the charger, issue #10) means full. */
uint8_t battery_percent(uint16_t value, bool plugged);

typedef enum {
    BATTERY_NOT_CHARGING,
    BATTERY_CHARGING,
    BATTERY_FULL,
} battery_charge_t;

/* The charge state, updated every 100 ms: a change has to hold for 5 s
 * (charging / full) or 200 ms (unplugged). */
typedef struct {
    battery_charge_t state;
    uint8_t          charging_count, full_count, unplugged_count;
} battery_charge_state_t;

void battery_charge_init(battery_charge_state_t *s);
void battery_charge_update(battery_charge_state_t *s, bool plugged, uint16_t value);

/* The level shown and reported, from a reading every 10 s: it follows the
 * measured percentage by one step at most every third reading, only up
 * while charging, only down otherwise, and goes to 100 when full. */
typedef struct {
    uint8_t shown;
    uint8_t count;
    bool    started;
} battery_level_state_t;

/* Returns true when the level shown changed (or on the first reading). */
bool battery_level_update(battery_level_state_t *s, uint8_t measured, battery_charge_t charge);
