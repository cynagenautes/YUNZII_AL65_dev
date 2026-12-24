// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include "quantum.h"
#include "battery_level.h"

/* The layers of the default keymap, as in the vendor firmware. AL_MAC and
 * AL_WIN move the default layer between the two halves (BASE <-> BASE,
 * FN <-> FN), and VIA saves the keymap by layer number, so a keymap must
 * keep this order. Named as Keychron does: FN is the layer Fn holds,
 * FN2 / FN3 are free. The vendor's names, in the same order: WIN_BASE,
 * WIN_FROW, WIN_FN, WIN_FROW_FN, then the same for MAC. */
enum al65_layers {
    WIN_BASE,
    WIN_FN,
    WIN_FN2,
    WIN_FN3,
    MAC_BASE,
    MAC_FN,
    MAC_FN2,
    MAC_FN3,
};

/* Keyboard keycodes, from QK_KB_0 in the order of the vendor firmware:
 * VIA (al65_via.json, customKeycodes) and the keymaps VIA saves on the
 * keyboard address them by number. A new one goes at the end, here and in
 * the VIA JSON. Those marked with a stage do nothing until that stage of
 * the port (issue #13). */
enum custom_keycodes {
    AL_24G = QK_KB_0, // 2.4G host (stage 3)
    AL_BT1,           // Bluetooth host 1 (stage 3)
    AL_BT2,           // Bluetooth host 2 (stage 3)
    AL_BT3,           // Bluetooth host 3 (stage 3)
    AL_MCTL,          // Mission Control (KC_MCTL)
    AL_LPAD,          // Launchpad (KC_LPAD)
    AL_LOPT,          // Left Option (left Alt)
    AL_LCMD,          // Left Command (left GUI), not stopped by Win Lock
    AL_RCMD,          // Right Command (right GUI), not stopped by Win Lock
    AL_MAC,           // Mac half of the keymap
    AL_WIN,           // Windows half of the keymap
    AL_WLCK,          // Win Lock, as GU_TOGG
    AL_RST,           // held for 3 s: all settings back to the defaults
    AL_BATT,          // battery level on the LEDs (stage 4)
    AL_UGMD,          // underglow: next mode (Shift: previous)
    AL_UGVU,          // underglow: brighter
    AL_UGVD,          // underglow: dimmer
    AL_WHTE,          // all LEDs white while held
};

/* lighting.c */
enum al65_reset_flash {
    AL65_RESET_FLASH_NONE,
    AL65_RESET_FLASH_DARK, // flashing before a settings reset: dark phase
    AL65_RESET_FLASH_LIT,  // and lit phase
};
extern bool    al65_led_white;       // AL_WHTE held: all LEDs white
extern uint8_t al65_led_reset_flash; // enum al65_reset_flash
void           al65_lighting_task(void);
bool           al65_lighting_toggle(void);

/* wireless.c */
enum link_state { LINK_OFF, LINK_CONNECTING, LINK_PAIRING, LINK_CONNECTED };
enum link_state al65_link(void);
uint32_t        al65_link_elapsed(void); // since the link state last changed
void            al65_wireless_restart(void);
enum al65_mode {
    AL65_MODE_USB,
    AL65_MODE_BT,
    AL65_MODE_24G,
    AL65_MODE_NONE = 0xFF, // before the switch was read
};
uint8_t al65_mode(void);            // the mode it is in: the switch, settled
uint8_t al65_switch_position(void); // the mode the switch says right now
bool    al65_host_reachable(void); // USB, or the wireless link is up
/* AL_BT1-3 / AL_24G: true when it acted on the key (its mode is on) */
bool al65_wireless_key(uint16_t keycode, bool pressed);
/* The LED of the wireless host, while connecting / pairing / just connected */
bool al65_wireless_indicator(uint8_t *led, uint8_t *r, uint8_t *g, uint8_t *b);

/* battery_monitor.c */
uint8_t          al65_battery_level(void);  // the level shown, 0-100
battery_charge_t al65_battery_charge(void);
bool             al65_battery_low(void);   // not charging, 10 % or less
bool             al65_battery_empty(void); // not charging, no USB power, 0 %
void             al65_battery_task(void);
extern bool      al65_led_battery_query; // AL_BATT held: the level on the number row

void al65_battery_report_again(void); // after a sleep: send the level again

/* sleep.c. No key for this long, connected wirelessly: first-level
 * sleep. A test build can shorten it (util/al65/TESTING.md). */
#ifndef AL65_IDLE_SLEEP_MS
#    define AL65_IDLE_SLEEP_MS 600000 // 10 minutes
#endif
void al65_sleep_task(void);
/* The last key, connection or wake-up, or when the 10 minutes ran out with a
 * key held down */
extern uint32_t al65_idle_since;

/* rtc_alarm.c */
extern volatile bool al65_rtc_alarm_fired;
bool                 al65_rtc_alarm_init(void);
void                 al65_rtc_alarm_arm(void);
void                 al65_rtc_alarm_disarm(void);
void                 al65_rtc_alarm_clear_flag(void);

/* lighting.c: all dark, LED power off (the keyboard sleeps, or the PC) */
void al65_lighting_sleep(bool sleeping);
