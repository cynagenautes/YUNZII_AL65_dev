// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#include "al65.h"

/* Pins outside the matrix (from the vendor firmware, keyboards/smart_kb16) */
#define AL65_USB_PULLUP_PIN A8 // high: D+ pull-up on, the PC sees the keyboard
#define AL65_LED_POWER_PIN A7  // high: power to the 153 LEDs
#define AL65_PLUG_IN_PIN B9    // high: USB power

void keyboard_pre_init_kb(void) {
    /* The board file sets DR10 to RTC_BOOTLOADER_FLAG on every boot, so that
     * any reset enters the bootloader. The vendor firmware never did, and
     * its bootloader is a modified one: keep the vendor behaviour. */
    BKP->DR10 = 0;

    gpio_set_pin_output(AL65_USB_PULLUP_PIN);
    gpio_write_pin_high(AL65_USB_PULLUP_PIN);
    gpio_write_pin_low(AL65_LED_POWER_PIN);
    gpio_set_pin_output(AL65_LED_POWER_PIN);
    /* The board file leaves B9 pulled up. Floating from here on, as in the
     * vendor firmware, so that it has long settled when the battery driver
     * first reads it (battery_driver_init(), in keyboard_init()). */
    gpio_set_pin_input(AL65_PLUG_IN_PIN);

    /* Settings saved by the vendor firmware (or any other, or an older
     * layout of this one) are laid out differently: start from the defaults
     * instead of reading them. The keyboard's data block carries the layout
     * (EECONFIG_KB_DATA_VERSION, config.h). */
    if (eeconfig_is_enabled() && !eeconfig_is_kb_datablock_valid()) {
        eeconfig_disable();
    }

    keyboard_pre_init_user();
}

/* Win Lock (keymap_config.no_gui, GU_TOGG) applies to the Windows half
 * only, as in the vendor firmware: moving to the Mac half turns it off and
 * remembers it, moving back turns it on again. Not saved: on the Mac half,
 * the saved setting keeps Win Lock on until something else saves the
 * keymap config. */
static bool win_lock_on_win_half;

static void win_lock_leave_win_half(void) {
    if (keymap_config.no_gui) {
        keymap_config.no_gui = false;
        win_lock_on_win_half = true;
    }
}

static void win_lock_enter_win_half(void) {
    if (win_lock_on_win_half) {
        keymap_config.no_gui = true;
        win_lock_on_win_half = false;
    }
}

static bool default_layer_is_mac(void) {
    uint8_t layer = get_highest_layer(default_layer_state);
    return layer == MAC_BASE || layer == MAC_FN;
}

/* AL_MAC / AL_WIN: BASE <-> BASE and FN <-> FN, saved. */
static void switch_half(bool to_mac) {
    switch (get_highest_layer(default_layer_state)) {
        case WIN_BASE:
            if (to_mac) set_single_persistent_default_layer(MAC_BASE);
            break;
        case WIN_FN:
            if (to_mac) set_single_persistent_default_layer(MAC_FN);
            break;
        case MAC_BASE:
            if (!to_mac) set_single_persistent_default_layer(WIN_BASE);
            break;
        case MAC_FN:
            if (!to_mac) set_single_persistent_default_layer(WIN_FN);
            break;
    }
    if (to_mac) {
        win_lock_leave_win_half();
    } else {
        win_lock_enter_win_half();
    }
}

/* AL_RST: held this long, the key LEDs flash three times (dark 600 ms, lit
 * 400 ms, as the vendor firmware), then all settings go back to the
 * defaults and the keyboard restarts. */
#define AL65_RESET_HOLD_MS 3000
#define AL65_RESET_FLASHES 3
#define AL65_RESET_FLASH_MS 1000
#define AL65_RESET_FLASH_DARK_MS 600
static bool     reset_held, reset_flashing;
static uint32_t reset_timer;

static void reset_task(void) {
    if (reset_held && timer_elapsed32(reset_timer) >= AL65_RESET_HOLD_MS) {
        reset_held     = false;
        reset_flashing = true;
        reset_timer    = timer_read32();
    }
    if (reset_flashing) {
        uint32_t t = timer_elapsed32(reset_timer);
        if (t >= AL65_RESET_FLASHES * AL65_RESET_FLASH_MS) {
            eeconfig_init();
            soft_reset_keyboard();
        }
        al65_led_reset_flash = t % AL65_RESET_FLASH_MS < AL65_RESET_FLASH_DARK_MS ? AL65_RESET_FLASH_DARK : AL65_RESET_FLASH_LIT;
    }
}

void housekeeping_task_kb(void) {
    reset_task();
    al65_battery_task();
    al65_sleep_task();
    al65_lighting_task();
    housekeeping_task_user();
}

#ifdef AL65_WL_STRESS
/* Test build only (util/al65/TESTING.md, issue #19): AL_BATT rewrites the
 * user word of the settings WL_STRESS_WRITES times, so that the write log of
 * the settings storage fills up several times and is consolidated (the
 * storage erased and written back), then types "wl ok". The other settings
 * and the VIA keymap must survive that, and a power cycle after it. */
#    define WL_STRESS_WRITES 3000
static void wl_stress(void) {
    for (uint16_t i = 0; i < WL_STRESS_WRITES; i++) {
        eeconfig_update_user((i & 1) ? 0x55AA55AAUL : 0xAA55AA55UL);
    }
    eeconfig_update_user(0);
    SEND_STRING("wl ok");
}
#endif

/* A keyboard keycode that stands for a standard one: held as that one. */
static bool press_as(uint16_t keycode, keyrecord_t *record) {
    if (record->event.pressed) {
        register_code16(keycode);
    } else {
        unregister_code16(keycode);
    }
    return false;
}

bool process_record_kb(uint16_t keycode, keyrecord_t *record) {
    if (!process_record_user(keycode, record)) {
        return false;
    }
    /* With a low battery the lighting stays off, and so do its keys */
    if (al65_battery_low() && (IS_RGB_MATRIX_KEYCODE(keycode) || IS_UNDERGLOW_KEYCODE(keycode) || (keycode >= AL_UGMD && keycode <= AL_UGVD))) {
        return false;
    }
    switch (keycode) {
        case AL_MCTL:
            return press_as(KC_MCTL, record);
        case AL_LPAD:
            return press_as(KC_LPAD, record);
        case AL_LOPT:
            return press_as(KC_LALT, record);
        /* Registered directly, these bypass Win Lock (it filters keycodes
         * on their way through the keymap): the vendor's Mac keys did. */
        case AL_LCMD:
            return press_as(KC_LGUI, record);
        case AL_RCMD:
            return press_as(KC_RGUI, record);
        case AL_MAC:
        case AL_WIN:
            if (record->event.pressed) {
                switch_half(keycode == AL_MAC);
            }
            return false;
        case AL_WLCK:
            if (record->event.pressed) {
                keymap_config.no_gui = !keymap_config.no_gui;
                eeconfig_update_keymap(&keymap_config);
            }
            return false;
        /* DFU has no time limit and needs the cable: on battery it would
         * only leave the keyboard dead until the switch goes to USB. */
        case QK_BOOT:
            return gpio_read_pin(AL65_PLUG_IN_PIN);
        case AL_RST:
            if (!reset_flashing) {
                reset_held = record->event.pressed;
                if (reset_held) {
                    reset_timer = timer_read32();
                }
            }
            return false;
        case RM_TOGG:
            if (record->event.pressed) {
                return al65_lighting_toggle();
            }
            return false;
        case AL_UGMD:
            if (record->event.pressed) {
                if (get_mods() & MOD_MASK_SHIFT) {
                    rgblight_step_reverse();
                } else {
                    rgblight_step();
                }
            }
            return false;
        case AL_UGVU:
            if (record->event.pressed) {
                rgblight_increase_val();
            }
            return false;
        case AL_UGVD:
            if (record->event.pressed) {
                rgblight_decrease_val();
            }
            return false;
        case AL_WHTE:
            al65_led_white = record->event.pressed;
            return false;
        case AL_BATT:
#ifdef AL65_WL_STRESS
            if (record->event.pressed) {
                wl_stress();
            }
#else
            al65_led_battery_query = record->event.pressed;
#endif
            return false;
        case AL_24G ... AL_BT3:
            al65_wireless_key(keycode, record->event.pressed);
            return false;
    }
    return true;
}

void keyboard_post_init_kb(void) {
    /* Columns use PA14 (SWCLK), PA15 and PB3: release both SWD and JTAG
     * (the board file only releases JTAG). No debugger can attach after
     * this, as with the vendor firmware.
     *
     * Written the way the vendor firmware does it, the only way seen to
     * work on the keyboard: back to the reset value first, then SWD and
     * JTAG off, here after the matrix is set up. A single write of
     * SWJ_CFG_DISABLE in keyboard_pre_init_kb() left PA14 to SWD (stage 0
     * test: the keys of column 8 were dead), why is not known. */
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_CFG_Msk);
    AFIO->MAPR |= AFIO_MAPR_SWJ_CFG_DISABLE;

    if (default_layer_is_mac()) {
        win_lock_leave_win_half();
    }

    al65_rtc_alarm_init();

    keyboard_post_init_user();
}

/* Entering the bootloader (QK_BOOT, issue #28). The vendor's bootloader
 * reads DR10 at reset and clears it: RTC_BOOTLOADER_FLAG enters DFU, any
 * other value starts the firmware unless Esc is held. The vendor firmware
 * wrote RTC_BOOTLOADER_JUST_UPLOADED here, so QK_BOOT only restarted. The
 * board file reserves DFU on every boot as well; keyboard_pre_init_kb()
 * drops that, so that an unexpected reset never stops in DFU. */
void bootloader_jump(void) {
    BKP->DR10 = RTC_BOOTLOADER_FLAG;
    NVIC_SystemReset();
}

void mcu_reset(void) {
    NVIC_SystemReset();
}
