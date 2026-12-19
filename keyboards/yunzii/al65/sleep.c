// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * Saving power, as the vendor firmware does (keyboards/smart_kb16/mk650/
 * mk650.c: sleep_mode(), First_Level_Sleep(), Second_Level_Sleep()):
 *
 *   - first-level sleep: connected wirelessly and no key for 10 minutes.
 *     The MCU stops (STOP mode), the module stays on and connected. A key
 *     wakes it and the next report first wakes the module. After 26 more
 *     minutes the RTC alarm (rtc_alarm.c) moves it on to the second level.
 *   - second-level sleep: the module off too. On the RTC alarm, when a
 *     wireless mode could not connect for 20 s (pair: 60 s), when the 2.4G
 *     dongle says the PC sleeps, and at 0 % battery without charging. A key
 *     wakes it and the module starts again on the switch's mode.
 *   - both are woken by a key (rows on EXTI; a bounce sleeps again), the USB
 *     cable and the mode switch.
 *   - 2.4G, the PC asleep: a key wakes the keyboard, and once the link is
 *     back the PC is shown some input so that it wakes too (the vendor
 *     firmware tapped KC_F24 there, this moves the mouse one step and back).
 *   - USB: while the PC sleeps (USB suspend), the LEDs are off and a key
 *     wakes the PC (USB remote wakeup).
 *
 * What differs from the vendor firmware: on USB it does not stop the MCU
 * while the PC sleeps (bus powered then) and does not move the mouse to
 * wake the PC (#4): QMK's remote wakeup is sent on a key press instead.
 * The keyboard config keeps QMK's own suspend loop off (no_startup_check),
 * so that the wireless modes run while a cable is plugged into a sleeping
 * PC: this does the USB part.
 */

#include "al65.h"
#include "module.h"
#include "event_log.h"
#include "usb_main.h"
#include "usb_util.h"

#define CONNECT_GIVE_UP_MS 20000
#define PAIR_GIVE_UP_MS 60000
#define USB_REINIT_MS 100        // after the first-level sleep
#define USB_SUSPEND_SETTLE_MS 500 // USB suspended this long: the PC sleeps
#define DEBOUNCE_MS 3
#define WAKE_PC_GRACE_MS 10000 // after the input that should wake the PC (2.4G)
#define USB_STATUS_REMOTE_WAKEUP 2U // GET_STATUS: the host allows remote wakeup (as chibios.c)

#define PLUG_IN_PIN B9
#define BT_MODE_PIN C15
#define PRF_MODE_PIN C14
#define USB_PULLUP_PIN A8
#define USB_DM_PIN A11
#define USB_DP_PIN A12
#define OSC_IN_PIN D0
#define OSC_OUT_PIN D1

static const pin_t rows[] = MATRIX_ROW_PINS;
static const pin_t cols[] = MATRIX_COL_PINS;
static const pin_t other_wake_pins[] = {PLUG_IN_PIN, BT_MODE_PIN, PRF_MODE_PIN};

uint32_t             al65_idle_since;
static volatile bool key_edge;
static bool          usb_reinit_pending;
static uint32_t      usb_reinit_at;

static void key_edge_cb(void *arg) {
    (void)arg;
    key_edge = true;
}

/* Every column low, the rows pulled up: any key pulls its row down. */
static void arm_wake_sources(void) {
    for (uint8_t i = 0; i < ARRAY_SIZE(cols); i++) {
        gpio_set_pin_output(cols[i]);
        gpio_write_pin_low(cols[i]);
    }
    for (uint8_t i = 0; i < ARRAY_SIZE(rows); i++) {
        gpio_set_pin_input_high(rows[i]);
        palSetLineCallback(rows[i], key_edge_cb, NULL);
        palEnableLineEvent(rows[i], PAL_EVENT_MODE_BOTH_EDGES);
    }
    for (uint8_t i = 0; i < ARRAY_SIZE(other_wake_pins); i++) {
        gpio_set_pin_input(other_wake_pins[i]);
        palEnableLineEvent(other_wake_pins[i], PAL_EVENT_MODE_BOTH_EDGES);
    }
}

static void disarm_wake_sources(void) {
    for (uint8_t i = 0; i < ARRAY_SIZE(rows); i++) {
        palDisableLineEvent(rows[i]);
    }
    for (uint8_t i = 0; i < ARRAY_SIZE(other_wake_pins); i++) {
        palDisableLineEvent(other_wake_pins[i]);
    }
}

static void stop_mode(void) {
    /* The vendor's power settings for STOP: LDO low power, and bits 10, 11
     * and 18-19 that the STM32F103 reserves; on the GD32F303 they set the
     * low-driver mode and the LDO voltage for deep sleep (issue #14). */
    PWR->CR |= PWR_CR_LPDS | (1 << 10) | (1 << 11) | (3 << 18);
    PWR->CR |= PWR_CR_CWUF | PWR_CR_CSBF;
    SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
    __WFI();
    SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
}

static bool any_row_low(void) {
    for (uint8_t n = 0; n < 10; n++) {
        for (uint8_t i = 0; i < ARRAY_SIZE(rows); i++) {
            if (!gpio_read_pin(rows[i])) return true;
        }
    }
    return false;
}

/* STOP until something wakes the keyboard. A key edge with no key down
 * once settled (a bounce) goes back to sleep. True when a key woke it. */
static bool sleep_until_woken(void) {
    bool by_key;
    key_edge = false;
    arm_wake_sources();
    for (;;) {
        stop_mode();
        by_key = key_edge;
        if (!by_key) break; // USB, the switch, the RTC alarm
        wait_ms(DEBOUNCE_MS);
        if (any_row_low()) break;
        key_edge = false;
    }
    disarm_wake_sources();
    return by_key;
}

static bool go_to_sleep(void) {
    al65_lighting_sleep(true);
    module_flush();
    usb_disconnect();
    gpio_write_pin_low(USB_PULLUP_PIN);
    gpio_set_pin_input(USB_DM_PIN);
    gpio_set_pin_input(USB_DP_PIN);
    palSetLineMode(OSC_IN_PIN, PAL_MODE_INPUT_ANALOG);
    palSetLineMode(OSC_OUT_PIN, PAL_MODE_INPUT_ANALOG);
    adcStop(&ADCD1);
    bool by_key = sleep_until_woken();
    AL65_LOG(EV_WAKE, 0, by_key, gpio_read_pin(PLUG_IN_PIN) | al65_rtc_alarm_fired << 1 | !gpio_read_pin(BT_MODE_PIN) << 2 | !gpio_read_pin(PRF_MODE_PIN) << 3);
    stm32_clock_init(); // STOP leaves the MCU on the internal 8 MHz
    matrix_init();      // the columns back to how QMK scans them
    adcStart(&ADCD1, NULL);
    al65_lighting_sleep(false);
    al65_idle_since = timer_read32();
    return by_key;
}

/* True when a key woke it */
static bool second_level_sleep(uint8_t cause) {
    AL65_LOG(EV_SLEEP, 2, cause, 0);
    (void)cause;
    module_stop();
    bool by_key = go_to_sleep();
    init_usb_driver(&USB_DRIVER);
    gpio_write_pin_high(USB_PULLUP_PIN);
    al65_wireless_restart();
    return by_key;
}

/* 2.4G, woken by a key while the PC sleeps: the key is lost (no link yet),
 * and once the link is back the dongle still says the PC sleeps. So, once
 * connected, show the PC some input (the vendor firmware tapped KC_F24
 * there, issue #4), and give it time to wake before its "asleep" counts
 * again. Without input the keyboard went straight back to sleep and the
 * PC never woke. */
static bool     wake_pc_on_connect;
static bool     pc_shown_input;
static uint32_t pc_shown_input_at;

static void show_pc_input(void) {
    /* one step and back: no key, nothing moves for good */
    static report_mouse_t nudge[] = {{.x = 1}, {.x = -1}};
    AL65_LOG(EV_NUDGE, 0, 0, 0);
    host_mouse_send(&nudge[0]);
    host_mouse_send(&nudge[1]);
}

static void first_level_sleep(void) {
    AL65_LOG(EV_SLEEP, 1, CAUSE_IDLE, 0);
    al65_rtc_alarm_arm();
    go_to_sleep();
    al65_rtc_alarm_disarm();
    if (al65_rtc_alarm_fired) {
        al65_rtc_alarm_fired = false;
        second_level_sleep(CAUSE_RTC);
        return;
    }
    gpio_write_pin_high(USB_PULLUP_PIN);
    usb_reinit_pending = true; // a little later, the vendor saw keys lost
    usb_reinit_at      = timer_read32();
    module_wake_before_next_report();
    al65_battery_report_again();
}

/* The PC sleeps (USB suspend, in USB mode): LEDs off; a key wakes it. */
static void usb_suspend_task(void) {
    static bool     asleep;
    static uint32_t suspended_since, last_key;
    bool            suspended = al65_mode() == AL65_MODE_USB && USB_DRIVER.state == USB_SUSPENDED;

    if (!suspended) {
        suspended_since = timer_read32();
        if (asleep) {
            asleep = false;
            al65_lighting_sleep(false);
        }
        return;
    }
    if (!asleep && timer_elapsed32(suspended_since) >= USB_SUSPEND_SETTLE_MS) {
        asleep   = true;
        last_key = last_matrix_activity_time();
        al65_lighting_sleep(true);
    }
    if (asleep && last_matrix_activity_time() != last_key) {
        last_key = last_matrix_activity_time();
        if (USB_DRIVER.status & USB_STATUS_REMOTE_WAKEUP) {
            usbWakeupHost(&USB_DRIVER);
        }
    }
}

void al65_sleep_task(void) {
    static uint32_t last_activity;
    static bool     was_connected;

    if (usb_reinit_pending && timer_elapsed32(usb_reinit_at) >= USB_REINIT_MS) {
        usb_reinit_pending = false;
        init_usb_driver(&USB_DRIVER);
    }
    usb_suspend_task();
#ifdef AL65_EVENT_LOG
    static uint8_t usb_state;
    if (USB_DRIVER.state != usb_state) {
        usb_state = USB_DRIVER.state;
        AL65_LOG(EV_USB, usb_state, 0, 0);
    }
#endif

    bool connected = al65_link() == LINK_CONNECTED;
    if (last_input_activity_time() != last_activity || (connected && !was_connected)) {
        last_activity   = last_input_activity_time();
        al65_idle_since = timer_read32();
    }
    was_connected = connected;

    if (al65_mode() != AL65_MODE_24G) {
        wake_pc_on_connect = false;
    }
    if (al65_battery_empty()) {
        wake_pc_on_connect = false;
        second_level_sleep(CAUSE_BATTERY);
        return;
    }
    if (al65_mode() != AL65_MODE_BT && al65_mode() != AL65_MODE_24G) {
        return;
    }
    switch (al65_link()) {
        case LINK_CONNECTED:
            if (wake_pc_on_connect) {
                wake_pc_on_connect = false;
                pc_shown_input     = true;
                pc_shown_input_at  = timer_read32();
                show_pc_input();
            }
            if (module_host_suspended()) { // 2.4G: the PC sleeps
                if (pc_shown_input && timer_elapsed32(pc_shown_input_at) < WAKE_PC_GRACE_MS) {
#ifdef AL65_EVENT_LOG
                    static uint32_t logged_for;
                    if (logged_for != pc_shown_input_at) {
                        logged_for = pc_shown_input_at;
                        AL65_LOG(EV_GRACE, 0, 0, 0);
                    }
#endif
                    break;
                }
                pc_shown_input     = false;
                wake_pc_on_connect = second_level_sleep(CAUSE_PC_ASLEEP);
#ifdef AL65_NO_WAKE_PC
                wake_pc_on_connect = false; // probe build: as the nightly before the fix
#endif
            } else if (timer_elapsed32(al65_idle_since) >= AL65_IDLE_SLEEP_MS) {
                first_level_sleep();
            }
            break;
        case LINK_CONNECTING:
            if (al65_link_elapsed() >= CONNECT_GIVE_UP_MS) {
                wake_pc_on_connect = false;
                second_level_sleep(CAUSE_CONNECT_TIMEOUT);
            }
            break;
        case LINK_PAIRING:
            if (al65_link_elapsed() >= PAIR_GIVE_UP_MS) {
                wake_pc_on_connect = false;
                second_level_sleep(CAUSE_PAIR_TIMEOUT);
            }
            break;
        default:
            break;
    }
}
