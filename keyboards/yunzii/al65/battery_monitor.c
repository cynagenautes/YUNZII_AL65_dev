// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * The battery, as the vendor firmware measures and shows it
 * (keyboards/smart_kb16/mk650/battery.c, adc.c, mk650.c), on QMK's battery
 * feature (BATTERY_DRIVER = custom): battery_level.c has the arithmetic.
 *
 *   - B1 is the battery through a divider, and also the charger's "charge
 *     complete" output (issue #10). It is read against the internal
 *     reference, 10 samples each, the lowest and highest dropped. QMK's
 *     analog driver cannot sample the reference on the F1 long enough, so
 *     this uses ChibiOS' ADC driver itself.
 *   - every 10 s a reading moves the level shown (battery_level.c); with
 *     USB power (B9) the charge state is followed every 100 ms
 *   - on Bluetooth, the level goes to the host when it changed and on each
 *     connection, once no key was pressed for a second (2.4 GHz has none)
 */

#include "al65.h"
#include "battery_driver.h"
#include "battery_level.h"
#include "module.h"

#define BATTERY_PIN B1
#define PLUG_IN_PIN B9 // high: USB power
#define SAMPLES 10
#define CHARGE_TICK_MS 100
#define REPORT_IDLE_MS 1000

static const ADCConversionGroup battery_adc = {
    .circular     = false,
    .num_channels = 2,
    .cr2          = ADC_CR2_TSVREFE, // the internal reference on
    .smpr1        = ADC_SMPR1_SMP_VREF(ADC_SAMPLE_239P5),
    .smpr2        = ADC_SMPR2_SMP_AN9(ADC_SAMPLE_239P5),
    .sqr1         = ADC_SQR1_NUM_CH(2),
    .sqr3         = ADC_SQR3_SQ1_N(ADC_CHANNEL_IN9) | ADC_SQR3_SQ2_N(ADC_CHANNEL_VREFINT),
};

static battery_charge_state_t charge;
static battery_level_state_t  level;
static uint16_t               value;
static bool                   report_pending;
static uint32_t               report_hold_from; // and not before a second from then

/* The mean of SAMPLES readings of one channel without the lowest and the
 * highest. */
static uint16_t trimmed_mean(const adcsample_t *buf, uint8_t channel) {
    uint32_t sum = 0;
    uint16_t lo = UINT16_MAX, hi = 0;
    for (uint8_t i = 0; i < SAMPLES; i++) {
        uint16_t v = buf[i * 2 + channel];
        sum += v;
        lo = v < lo ? v : lo;
        hi = v > hi ? v : hi;
    }
    return (sum - lo - hi) / (SAMPLES - 2);
}

static uint16_t measure(void) {
    static adcsample_t buf[SAMPLES * 2];
    if (adcConvert(&ADCD1, &battery_adc, buf, SAMPLES) != MSG_OK) {
        return value;
    }
    return battery_value(trimmed_mean(buf, 0), trimmed_mean(buf, 1));
}

static bool plugged(void) {
    return gpio_read_pin(PLUG_IN_PIN);
}

void battery_driver_init(void) {
    palSetLineMode(BATTERY_PIN, PAL_MODE_INPUT_ANALOG);
    gpio_set_pin_input(PLUG_IN_PIN);
    adcStart(&ADCD1, NULL);
    battery_charge_init(&charge);
    /* The charge state before the first reading, as the vendor's loop_10Hz()
     * has it: with USB power it is "charging" from the start, and an empty
     * battery on the cable does not send the keyboard to sleep (issue #44).
     * No reading yet (value is 0): from "not charging" only the cable
     * counts, "full" needs a reading and 5 s. */
    battery_charge_update(&charge, plugged(), value);
}

uint8_t battery_driver_sample_percent(void) {
    value = measure();
    if (battery_level_update(&level, battery_percent(value, plugged()), charge.state)) {
        report_pending = true;
    }
    return level.shown;
}

/* ---- What the rest of the keyboard sees ---- */

uint8_t al65_battery_level(void) {
    return level.shown;
}

battery_charge_t al65_battery_charge(void) {
    return charge.state;
}

/* 0 % and not charging, from a real reading (a failed one leaves it 0).
 * Never with USB power: the charge state follows the cable 100 ms late at
 * the most, and sleep.c would take the keyboard off the bus (issue #44). */
bool al65_battery_empty(void) {
    return value > 0 && level.shown == 0 && charge.state == BATTERY_NOT_CHARGING && !plugged();
}

bool al65_battery_low(void) {
    return charge.state == BATTERY_NOT_CHARGING && level.shown <= 10;
}

void al65_battery_report_again(void) {
    report_pending   = true;
    report_hold_from = timer_read32(); // the key that woke us is not "activity" yet
}

void al65_battery_task(void) {
    static uint32_t charge_timer;
    if (timer_elapsed32(charge_timer) >= CHARGE_TICK_MS) {
        charge_timer = timer_read32();
        battery_charge_update(&charge, plugged(), value);
    }

    static bool was_connected;
    bool        connected = al65_mode() == AL65_MODE_BT && module_is_connected();
    if (connected && !was_connected) {
        report_pending = true; // a new connection learns the level
    }
    was_connected = connected;
    if (connected && report_pending && last_input_activity_elapsed() >= REPORT_IDLE_MS && timer_elapsed32(report_hold_from) >= REPORT_IDLE_MS) {
        report_pending = false;
        module_send_battery(level.shown);
    }
}
