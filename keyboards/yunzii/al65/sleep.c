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
 *     cable and the mode switch. EXTI only sees edges and what happens once it
 *     is set up, and stopping the module takes 120 ms before that: so what
 *     counts is what changed since the decision to sleep (issue #61).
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
#define MATRIX_SETTLE_MS 20  // after a wake-up: QMK has debounced the key held
#define STOP_REFUSED_MAX 100 // WFIs in a row that no wake-up line ended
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

uint32_t        al65_idle_since;
static bool     usb_reinit_pending;
static uint32_t usb_reinit_at;

/* What the keyboard went by when it decided to sleep. Anything else, on the
 * way to STOP mode or in it, is new and wakes it. */
static struct {
    uint8_t mode; // enum al65_mode: the switch
    bool    usb_power;
    uint8_t rows; // with a key down, a bit each
} known;
static uint32_t woken_at;

/* Test build only (util/al65/TESTING.md): the way to the first STOP of a sleep
 * takes AL65_SLEEP_HOLD_MS longer in go_to_sleep(), and as long again with
 * interrupts off right before the WFI, to be hit by hand. */
#ifdef AL65_SLEEP_HOLD_MS
#    define HOLD_BEFORE_WFI()                                                  \
        do {                                                                   \
            if ((RCC->CFGR & RCC_CFGR_SWS) == RCC_CFGR_SWS_PLL) {              \
                chSysPolledDelayX((STM32_SYSCLK / 1000) * AL65_SLEEP_HOLD_MS); \
            }                                                                  \
        } while (0)
#else
#    define AL65_SLEEP_HOLD_MS 0
#    define HOLD_BEFORE_WFI()
#endif

/* Before a sleep. known.usb_power is al65_sleep_task()'s, read before it
 * decided. Of the keys, those QMK has seen: one still in its debounce is new.
 * Right after a wake-up (0 % battery sleeps again at once) QMK has seen none
 * yet: then the key that woke the keyboard stays known, or it would wake it
 * over and over for as long as it is held. */
static void remember_state(void) {
    known.mode = al65_mode() == AL65_MODE_NONE ? al65_switch_position() : al65_mode();
    if (timer_elapsed32(woken_at) >= MATRIX_SETTLE_MS) known.rows = 0;
    for (uint8_t row = 0; row < MATRIX_ROWS; row++) {
        if (matrix_get_row(row)) known.rows |= 1 << row;
    }
}

static bool usb_or_switch_changed(void) {
    return gpio_read_pin(PLUG_IN_PIN) != known.usb_power || al65_switch_position() != known.mode;
}

/* Every column low, the rows pulled up: any key pulls its row down. */
static void select_all_columns(void) {
    for (uint8_t i = 0; i < ARRAY_SIZE(cols); i++) {
        gpio_set_pin_output(cols[i]);
        gpio_write_pin_low(cols[i]);
    }
    for (uint8_t i = 0; i < ARRAY_SIZE(rows); i++) {
        gpio_set_pin_input_high(rows[i]);
    }
}

static uint8_t rows_low(void) {
    uint8_t low = 0;
    for (uint8_t i = 0; i < ARRAY_SIZE(rows); i++) {
        if (!gpio_read_pin(rows[i])) low |= 1 << i;
    }
    return low;
}

/* A row went low and still is once it settled: a key. A bounce is none, and
 * a key let go is one less that is known. */
static bool key_pressed(void) {
    if (rows_low() == known.rows) return false;
    wait_ms(DEBOUNCE_MS);
    uint8_t low = 0;
    for (uint8_t n = 0; n < 10; n++) {
        low |= rows_low();
    }
    bool pressed = low & ~known.rows;
    known.rows   = low;
    return pressed;
}

static void arm_wake_sources(void) {
    for (uint8_t i = 0; i < ARRAY_SIZE(rows); i++) {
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

/* One WFI in STOP mode. False if none of the wake-up lines ended it.
 *
 * Interrupts are off (PRIMASK) from the last look at the pins to the WFI: an
 * edge in between stays pending, and a pending interrupt ends the WFI, or
 * lets it fall through, whatever PRIMASK says. ChibiOS' locks use BASEPRI,
 * and what that masks does not. The handlers run once interrupts are back on.
 *
 * The system tick comes every 10 us and would do the same: it is stopped, as
 * STOP mode would. */
static bool stop_mode(void) {
    bool wake_line = true;

    /* The vendor's power settings for STOP: LDO low power, and bits 10, 11
     * and 18-19 that the STM32F103 reserves; on the GD32F303 they set the
     * low-driver mode and the LDO voltage for deep sleep (issue #14). */
    PWR->CR |= PWR_CR_LPDS | (1 << 10) | (1 << 11) | (3 << 18);
    PWR->CR |= PWR_CR_CWUF | PWR_CR_CSBF;

    __disable_irq();
    SysTick->CTRL &= ~SysTick_CTRL_ENABLE_Msk;
    SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk;
    if (rows_low() == known.rows && !usb_or_switch_changed() && !al65_rtc_alarm_fired) {
        SCB->SCR |= SCB_SCR_SLEEPDEEP_Msk;
        HOLD_BEFORE_WFI();
        __DSB();
        __WFI();
        SCB->SCR &= ~SCB_SCR_SLEEPDEEP_Msk;
        wake_line = EXTI->PR & EXTI->IMR;
    }
    SysTick->CTRL |= SysTick_CTRL_ENABLE_Msk;
    __enable_irq();
    __ISB();
    return wake_line;
}

/* STOP until something the keyboard is woken by happened, before the STOP or
 * in it: true for a key, the USB cable or the switch, false for the RTC alarm.
 *
 * Anything else goes back to sleep: a bounce, or an interrupt that came as
 * the WFI was executed. Those are few. Should the MCU refuse to stop (an
 * interrupt nobody serves), the keyboard stays awake: no busy loop. */
static bool sleep_until_woken(bool with_alarm) {
    uint8_t refused = 0;
    bool    by_user = true;

    arm_wake_sources();
    while (!usb_or_switch_changed() && !key_pressed() && refused < STOP_REFUSED_MAX) {
        if (al65_rtc_alarm_fired) {
            by_user = false;
            break;
        }
        if (!with_alarm) al65_rtc_alarm_clear_flag();
        refused = stop_mode() ? 0 : refused + 1;
    }
    disarm_wake_sources();
    return by_user;
}

/* Returns as sleep_until_woken(). The module is let finish even when a key was
 * pressed meanwhile: it gets the same commands as after a sleep, only sooner. */
static bool go_to_sleep(bool with_alarm) {
    bool woken = false;

    al65_lighting_sleep(true);
    select_all_columns();
#if AL65_SLEEP_HOLD_MS
    uint32_t from = timer_read32();
    while (!woken && timer_elapsed32(from) < AL65_SLEEP_HOLD_MS) {
        module_flushed(); // the module gets its stop command on time
        woken = key_pressed();
        wait_ms(1);
    }
#endif
    while (!module_flushed()) {
        if (!woken) woken = key_pressed();
        wait_ms(1);
    }
    usb_disconnect();
    gpio_write_pin_low(USB_PULLUP_PIN);
    gpio_set_pin_input(USB_DM_PIN);
    gpio_set_pin_input(USB_DP_PIN);
    palSetLineMode(OSC_IN_PIN, PAL_MODE_INPUT_ANALOG);
    palSetLineMode(OSC_OUT_PIN, PAL_MODE_INPUT_ANALOG);
    adcStop(&ADCD1);
    if (!woken) woken = sleep_until_woken(with_alarm);
    /* STOP leaves the MCU on the internal 8 MHz. If it never stopped, the
     * clock is as it was, and the stop command may still be on its way out of
     * the UART (issue #62): leave it alone. */
    if ((RCC->CFGR & RCC_CFGR_SWS) != RCC_CFGR_SWS_PLL) stm32_clock_init();
    matrix_init(); // the columns back to how QMK scans them
    adcStart(&ADCD1, NULL);
    al65_lighting_sleep(false);
    al65_idle_since = woken_at = timer_read32();
    return woken;
}

static void stop_module_and_sleep(void) {
    al65_rtc_alarm_fired = false;
    module_stop();
    go_to_sleep(false);
    init_usb_driver(&USB_DRIVER);
    gpio_write_pin_high(USB_PULLUP_PIN);
    al65_wireless_restart();
    woken_at = timer_read32(); // again: init_usb_driver() waits, and QMK has not scanned the keys yet
}

static void second_level_sleep(void) {
    remember_state();
    stop_module_and_sleep();
}

static void first_level_sleep(void) {
    remember_state();
    al65_rtc_alarm_arm();
    bool by_user = go_to_sleep(true);
    al65_rtc_alarm_disarm();
    if (!by_user) { // the RTC alarm
        stop_module_and_sleep();
        return;
    }
    gpio_write_pin_high(USB_PULLUP_PIN);
    usb_reinit_pending = true; // a little later, the vendor saw keys lost
    usb_reinit_at      = timer_read32();
    module_wake_before_next_report();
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

/* QMK's activity time only moves when the matrix changes, so a key held down
 * does not count there. Asleep, its release would be taken for a bounce and
 * never be sent: the host, still connected through the module, would keep the
 * key pressed (issue #43). */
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

    known.usb_power = gpio_read_pin(PLUG_IN_PIN); // before al65_battery_empty() looks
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
                    al65_idle_since = timer_read32();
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
