// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#include "battery_level.h"

/* Readings at the vendor firmware's percentages (battery.h) */
#define BATT_OFF 3200
#define BATT_5 3300
#define BATT_10 3470
#define BATT_40 3630
#define BATT_60 3760
#define BATT_80 3930
#define BATT_85 3980
#define BATT_99 4150

/* With USB power, the charger pulls B1 down when the charge is complete
 * (BAT_ADC/NSTDBY on the board, issue #10): a reading under this is
 * "full". The vendor firmware also tested readPin(B1), which reads 0 on an
 * analog pin, so only this counts. Measured on the keyboard: 4117-4153
 * while charging near the end, 527-532 once full (B1 then reads 0 as a
 * digital input too). */
#define FULL_BELOW 900

#define CHARGE_CHANGE_COUNT 50 // 100 ms ticks: 5 s
#define UNPLUGGED_COUNT 2      // ticks before "not charging"
#define LEVEL_STEP_READINGS 3  // readings per step of the level shown
#define FULL_READINGS 2        // readings while full before 100 %

uint16_t battery_value(uint16_t adc_b1, uint16_t adc_vref) {
    return adc_vref ? (uint32_t)adc_b1 * 1764 / adc_vref : 0;
}

static uint8_t between(uint16_t value, uint16_t low, uint16_t high, uint8_t at_low, uint8_t span) {
    return at_low + (uint32_t)(value - low) * span / (high - low);
}

uint8_t battery_percent(uint16_t value, bool plugged) {
    if (value > BATT_99 || (plugged && value < FULL_BELOW)) return 100;
    if (value > BATT_85) return between(value, BATT_85, BATT_99, 85, 14);
    if (value > BATT_80) return between(value, BATT_80, BATT_85, 80, 5);
    if (value > BATT_60) return between(value, BATT_60, BATT_80, 60, 20);
    if (value > BATT_40) return between(value, BATT_40, BATT_60, 40, 20);
    if (value > BATT_10) return between(value, BATT_10, BATT_40, 10, 30);
    if (value > BATT_5) return between(value, BATT_5, BATT_10, 5, 5);
    if (value > BATT_OFF) return between(value, BATT_OFF, BATT_5, 0, 5);
    return 0; // the vendor firmware kept the last level at exactly BATT_OFF
}

void battery_charge_init(battery_charge_state_t *s) {
    *s = (battery_charge_state_t){
        .state           = BATTERY_NOT_CHARGING,
        .charging_count  = CHARGE_CHANGE_COUNT,
        .full_count      = CHARGE_CHANGE_COUNT,
        .unplugged_count = 0,
    };
}

void battery_charge_update(battery_charge_state_t *s, bool plugged, uint16_t value) {
    if (!plugged) {
        if (s->unplugged_count < UNPLUGGED_COUNT) {
            s->unplugged_count++; // a short drop of USB power is no unplug
            return;
        }
        s->state          = BATTERY_NOT_CHARGING;
        s->full_count     = CHARGE_CHANGE_COUNT;
        s->charging_count = CHARGE_CHANGE_COUNT;
        return;
    }
    s->unplugged_count = 0;
    if (s->state != BATTERY_NOT_CHARGING && value <= FULL_BELOW) {
        s->charging_count = 0;
        if (s->full_count < CHARGE_CHANGE_COUNT) {
            s->full_count++;
        } else {
            s->state = BATTERY_FULL;
        }
    } else {
        s->full_count = 0;
        if (s->charging_count < CHARGE_CHANGE_COUNT) {
            s->charging_count++;
        } else {
            s->state = BATTERY_CHARGING;
        }
    }
}

bool battery_level_update(battery_level_state_t *s, uint8_t measured, battery_charge_t charge) {
    if (!s->started) {
        s->started = true;
        s->shown   = measured;
        s->count   = 0;
        return true;
    }
    uint8_t before = s->shown;
    switch (charge) {
        case BATTERY_CHARGING:
            if (measured <= s->shown) {
                s->count = 0;
            } else if (++s->count >= LEVEL_STEP_READINGS) {
                s->count = 0;
                s->shown++;
            }
            break;
        case BATTERY_FULL:
            if (++s->count >= FULL_READINGS) {
                s->count = 0;
                s->shown = 100;
            }
            break;
        case BATTERY_NOT_CHARGING:
            if (measured >= s->shown) {
                s->count = 0;
            } else if (++s->count >= LEVEL_STEP_READINGS) {
                s->count = 0;
                s->shown--;
            }
            break;
    }
    return s->shown != before;
}
