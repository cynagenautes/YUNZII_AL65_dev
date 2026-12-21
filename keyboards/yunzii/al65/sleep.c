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
 *     A key held down all that time is no idle keyboard: the 10 minutes
 *     start over (issue #43).
 *   - second-level sleep: the module off too. On the RTC alarm, when a
 *     wireless mode could not connect for 20 s (pair: 60 s), when the 2.4G
 *     dongle says the PC sleeps, and at 0 % battery without USB power. A key
 *     wakes it and the module starts again on the switch's mode.
 *   - both are woken by a key (rows on EXTI; a bounce sleeps again), the USB
 *     cable and the mode switch.
 *   - USB: while the PC sleeps (USB suspend), the LEDs are off and a key
 *     wakes the PC (USB remote wakeup). Once the bus is back, the mouse
 *     moves one step and back (Keychron's way, see show_pc_input()).
 *
 * What differs from the vendor firmware: on USB it does not stop the MCU
 * while the PC sleeps (bus powered then), and after waking the PC it moves
 * the mouse instead of tapping KC_F24.
 * The keyboard config keeps QMK's own suspend loop off (no_startup_check),
 * so that the wireless modes run while a cable is plugged into a sleeping
 * PC: this does the USB part.
 */

#include "al65.h"
#include "module.h"
#include "usb_main.h"
#include "usb_util.h"

#define CONNECT_GIVE_UP_MS 20000
#define PAIR_GIVE_UP_MS 60000
#define USB_REINIT_MS 100        // after the first-level sleep
#define USB_SUSPEND_SETTLE_MS 500 // USB suspended this long: the PC sleeps
#define DEBOUNCE_MS 3
#define USB_STATUS_REMOTE_WAKEUP 2U // GET_STATUS: the host allows remote wakeup (as chibios.c)
#define USB_WAKE_INPUT_MS 200       // after the remote wakeup: the input that keeps the PC awake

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
 * once settled (a bounce) goes back to sleep. */
static void sleep_until_woken(void) {
    key_edge = false;
    arm_wake_sources();
    for (;;) {
        stop_mode();
        if (!key_edge) break; // USB, the switch, the RTC alarm
        wait_ms(DEBOUNCE_MS);
        if (any_row_low()) break;
        key_edge = false;
    }
    disarm_wake_sources();
}

static void go_to_sleep(void) {
    al65_lighting_sleep(true);
    module_flush();
    usb_disconnect();
    gpio_write_pin_low(USB_PULLUP_PIN);
    gpio_set_pin_input(USB_DM_PIN);
    gpio_set_pin_input(USB_DP_PIN);
    palSetLineMode(OSC_IN_PIN, PAL_MODE_INPUT_ANALOG);
    palSetLineMode(OSC_OUT_PIN, PAL_MODE_INPUT_ANALOG);
    adcStop(&ADCD1);
    sleep_until_woken();
    stm32_clock_init(); // STOP leaves the MCU on the internal 8 MHz
    matrix_init();      // the columns back to how QMK scans them
    adcStart(&ADCD1, NULL);
    al65_lighting_sleep(false);
    al65_idle_since = timer_read32();
}

static void second_level_sleep(void) {
    module_stop();
    go_to_sleep();
    init_usb_driver(&USB_DRIVER);
    gpio_write_pin_high(USB_PULLUP_PIN);
    al65_wireless_restart();
}

static void first_level_sleep(void) {
    al65_rtc_alarm_arm();
    go_to_sleep();
    al65_rtc_alarm_disarm();
    if (al65_rtc_alarm_fired) {
        al65_rtc_alarm_fired = false;
        second_level_sleep();
        return;
    }
    gpio_write_pin_high(USB_PULLUP_PIN);
    usb_reinit_pending = true; // a little later, the vendor saw keys lost
    usb_reinit_at      = timer_read32();
    module_wake_before_next_report();
    al65_keepalive_restart();
    al65_battery_report_again();
}

/* After a key woke the PC: the key itself was pressed while the bus slept
 * and never reached the PC, and only a change is sent again. Without input
 * Windows (Modern Standby) put the bus back to sleep about a second later
 * and Android kept its screen off: a second key was needed. A mouse step
 * and back is input to the PC that types nothing and binds to nothing.
 *
 * Taken from Keychron's firmware: usb_remote_wakeup() in
 * keyboards/keychron/common/wireless/transport.c of Keychron/qmk_firmware
 * (branch 2025q3), which waits 300 ms after usbWakeupHost() and then
 * moves the mouse left and right ("Wiggle to wakeup"). The firmware on
 * master did the same after issue #4.
 *
 * Not at once: ChibiOS takes the bus as active 2 ms after the remote
 * wakeup, long before the PC polls again (logged: a nudge sent then was
 * still queued 200 ms later and did not keep the PC awake, while a key
 * pressed 170 ms after the wakeup did). 200 ms was checked on Windows
 * and Android; Keychron waits 300. */
static void show_pc_input(void) {
    static report_mouse_t nudge[] = {{.x = 1}, {.x = -1}};
    host_mouse_send(&nudge[0]);
    host_mouse_send(&nudge[1]);
}

/* The PC sleeps (USB suspend, in USB mode): LEDs off; a key wakes it, and
 * once the bus is back the PC is shown some input. */
static void usb_suspend_task(void) {
    static bool     asleep, woke_pc;
    static uint32_t suspended_since, last_key, woke_pc_at;
    bool            suspended = al65_mode() == AL65_MODE_USB && USB_DRIVER.state == USB_SUSPENDED;

    if (!suspended) {
        suspended_since = timer_read32();
        if (asleep) {
            asleep = false;
            al65_lighting_sleep(false);
        }
        if (woke_pc && (al65_mode() != AL65_MODE_USB || USB_DRIVER.state != USB_ACTIVE)) {
            woke_pc = false;
        } else if (woke_pc && timer_elapsed32(woke_pc_at) >= USB_WAKE_INPUT_MS) {
            woke_pc = false;
            show_pc_input();
        }
        return;
    }
    if (!asleep && timer_elapsed32(suspended_since) >= USB_SUSPEND_SETTLE_MS) {
        asleep   = true;
        last_key = last_matrix_activity_time();
        al65_lighting_sleep(true);
    }
    if (woke_pc && timer_elapsed32(woke_pc_at) >= USB_WAKE_INPUT_MS) {
        woke_pc = false; // the bus slept again before it was shown input
    }
    if (asleep && last_matrix_activity_time() != last_key) {
        last_key = last_matrix_activity_time();
        if (USB_DRIVER.status & USB_STATUS_REMOTE_WAKEUP) {
            usbWakeupHost(&USB_DRIVER);
            woke_pc    = true;
            woke_pc_at = timer_read32();
        }
    }
}

/* QMK's activity time only moves when the matrix changes: a key that is
 * held down does not count there. The vendor firmware looked at the matrix
 * itself (key_pressd_update_heartbeat_time()). Asleep with a key down, its
 * release would be taken for a bounce and never be sent: the host, still
 * connected through the module, would keep the key pressed (issue #43). */
static bool any_key_held(void) {
    for (uint8_t row = 0; row < MATRIX_ROWS; row++) {
        if (matrix_get_row(row)) return true;
    }
    return false;
}

void al65_sleep_task(void) {
    static uint32_t last_activity;
    static bool     was_connected;

    if (usb_reinit_pending && timer_elapsed32(usb_reinit_at) >= USB_REINIT_MS) {
        usb_reinit_pending = false;
        init_usb_driver(&USB_DRIVER);
    }
    usb_suspend_task();

    bool connected = al65_link() == LINK_CONNECTED;
    if (last_input_activity_time() != last_activity || (connected && !was_connected)) {
        last_activity   = last_input_activity_time();
        al65_idle_since = timer_read32();
    }
    was_connected = connected;

    if (al65_battery_empty()) {
        second_level_sleep();
        return;
    }
    if (al65_mode() != AL65_MODE_BT && al65_mode() != AL65_MODE_24G) {
        return;
    }
    switch (al65_link()) {
        case LINK_CONNECTED:
            if (module_host_suspended()) {
                second_level_sleep(); // 2.4G: the PC sleeps
            } else if (timer_elapsed32(al65_idle_since) >= AL65_IDLE_SLEEP_MS) {
                if (any_key_held()) {
                    al65_idle_since = timer_read32(); // looked at only here, not on every pass
                } else {
                    first_level_sleep();
                }
            }
            break;
        case LINK_CONNECTING:
            if (al65_link_elapsed() >= CONNECT_GIVE_UP_MS) second_level_sleep();
            break;
        case LINK_PAIRING:
            if (al65_link_elapsed() >= PAIR_GIVE_UP_MS) second_level_sleep();
            break;
        default:
            break;
    }
}
