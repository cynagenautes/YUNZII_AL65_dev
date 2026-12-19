// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#include QMK_KEYBOARD_H

/* The vendor's default keymap (keyboards/smart_kb16/mk650), with standard
 * keycodes where QMK has them: Win Lock is GU_TOGG, the Mac modifiers are
 * KC_LOPT / KC_LCMD / KC_RCMD (Win Lock only applies to the Windows half,
 * see al65.c), Mission Control and Launchpad KC_MCTL / KC_LPAD, the key
 * lighting RM_*. The AL_* keycodes are in al65.h.
 *
 * One change from the vendor: Fn holds the FROW layer instead of the FN
 * layer. FROW is F1-F12 on the number row, the vendor's Fn keys that do
 * not clash with them, and transparent everywhere else (to BASE under it).
 * The Fn number row keys of the vendor (media, volume, brightness...) are
 * left on the FN layers, which no key reaches any more; VIA can still put
 * them on a key. */
const uint16_t PROGMEM keymaps[][MATRIX_ROWS][MATRIX_COLS] = {
    [WIN_BASE] = LAYOUT(
        KC_ESC,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC, KC_DEL,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS, KC_PGUP,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT,          KC_ENT,  KC_PGDN,
        KC_LSFT,          KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT, KC_UP,   KC_END,
        KC_LCTL, KC_LGUI, KC_LALT,                            KC_SPC,                    KC_RALT, MO(WIN_FROW), KC_RCTL, KC_LEFT, KC_DOWN, KC_RGHT
    ),
    [WIN_FROW] = LAYOUT(
        KC_GRV,  KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,   KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,  RM_TOGG, AL_UGMD,
        _______, AL_BT1,  AL_BT2,  AL_BT3,  AL_24G,  _______, _______, _______, _______, _______, _______, _______, _______, RM_NEXT, AL_UGVU,
        _______, AL_MAC,  _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,          RM_HUEU, AL_UGVD,
        _______,          AL_WHTE, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, RM_VALU, _______,
        _______, GU_TOGG, _______,                            AL_RST,                    _______, _______, AL_BATT, RM_SPDD, RM_VALD, RM_SPDU
    ),
    [WIN_FN] = LAYOUT(
        KC_GRV,  KC_BRID, KC_BRIU, G(KC_TAB), KC_MYCM, KC_MAIL, KC_WHOM, KC_MPRV, KC_MPLY, KC_MNXT, KC_MUTE, KC_VOLD, KC_VOLU, RM_TOGG, AL_UGMD,
        _______, AL_BT1,  AL_BT2,  AL_BT3,  AL_24G,  _______, _______, _______, _______, _______, _______, _______, _______, RM_NEXT, AL_UGVU,
        _______, AL_MAC,  _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,          RM_HUEU, AL_UGVD,
        _______,          AL_WHTE, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, RM_VALU, _______,
        _______, GU_TOGG, _______,                            AL_RST,                    _______, _______, AL_BATT, RM_SPDD, RM_VALD, RM_SPDU
    ),
    [WIN_FROW_FN] = LAYOUT(
        KC_GRV,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    _______, _______, RM_TOGG, AL_UGMD,
        _______, AL_BT1,  AL_BT2,  AL_BT3,  AL_24G,  _______, _______, _______, _______, _______, _______, _______, _______, RM_NEXT, AL_UGVU,
        _______, AL_MAC,  _______, _______, _______, _______, _______, _______, _______, _______, _______, _______,          RM_HUEU, AL_UGVD,
        _______,          AL_WHTE, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, RM_VALU, _______,
        _______, GU_TOGG, _______,                            AL_RST,                    _______, _______, AL_BATT, RM_SPDD, RM_VALD, RM_SPDU
    ),
    [MAC_BASE] = LAYOUT(
        KC_ESC,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    KC_MINS, KC_EQL,  KC_BSPC, KC_DEL,
        KC_TAB,  KC_Q,    KC_W,    KC_E,    KC_R,    KC_T,    KC_Y,    KC_U,    KC_I,    KC_O,    KC_P,    KC_LBRC, KC_RBRC, KC_BSLS, KC_PGUP,
        KC_CAPS, KC_A,    KC_S,    KC_D,    KC_F,    KC_G,    KC_H,    KC_J,    KC_K,    KC_L,    KC_SCLN, KC_QUOT,          KC_ENT,  KC_PGDN,
        KC_LSFT,          KC_Z,    KC_X,    KC_C,    KC_V,    KC_B,    KC_N,    KC_M,    KC_COMM, KC_DOT,  KC_SLSH, KC_RSFT, KC_UP,   KC_END,
        KC_LCTL, KC_LOPT, KC_LCMD,                            KC_SPC,                    KC_RCMD, MO(MAC_FROW), KC_RCTL, KC_LEFT, KC_DOWN, KC_RGHT
    ),
    [MAC_FROW] = LAYOUT(
        KC_GRV,  KC_F1,   KC_F2,   KC_F3,   KC_F4,   KC_F5,   KC_F6,   KC_F7,   KC_F8,   KC_F9,   KC_F10,  KC_F11,  KC_F12,  RM_TOGG, AL_UGMD,
        _______, AL_BT1,  AL_BT2,  AL_BT3,  AL_24G,  _______, _______, _______, _______, _______, _______, _______, _______, RM_NEXT, AL_UGVU,
        _______, _______, AL_WIN,  _______, _______, _______, _______, _______, _______, _______, _______, _______,          RM_HUEU, AL_UGVD,
        _______,          AL_WHTE, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, RM_VALU, _______,
        _______, _______, _______,                            AL_RST,                    _______, _______, AL_BATT, RM_SPDD, RM_VALD, RM_SPDU
    ),
    [MAC_FN] = LAYOUT(
        KC_GRV,  KC_BRID, KC_BRIU, KC_LPAD, KC_MCTL, _______, _______, KC_MPRV, KC_MPLY, KC_MNXT, KC_MUTE, KC_VOLD, KC_VOLU, RM_TOGG, AL_UGMD,
        _______, AL_BT1,  AL_BT2,  AL_BT3,  AL_24G,  _______, _______, _______, _______, _______, _______, _______, _______, RM_NEXT, AL_UGVU,
        _______, _______, AL_WIN,  _______, _______, _______, _______, _______, _______, _______, _______, _______,          RM_HUEU, AL_UGVD,
        _______,          AL_WHTE, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, RM_VALU, _______,
        _______, _______, _______,                            AL_RST,                    _______, _______, AL_BATT, RM_SPDD, RM_VALD, RM_SPDU
    ),
    [MAC_FROW_FN] = LAYOUT(
        KC_GRV,  KC_1,    KC_2,    KC_3,    KC_4,    KC_5,    KC_6,    KC_7,    KC_8,    KC_9,    KC_0,    _______, _______, RM_TOGG, AL_UGMD,
        _______, AL_BT1,  AL_BT2,  AL_BT3,  AL_24G,  _______, _______, _______, _______, _______, _______, _______, _______, RM_NEXT, AL_UGVU,
        _______, _______, AL_WIN,  _______, _______, _______, _______, _______, _______, _______, _______, _______,          RM_HUEU, AL_UGVD,
        _______,          AL_WHTE, _______, _______, _______, _______, _______, _______, _______, _______, _______, _______, RM_VALU, _______,
        _______, _______, _______,                            AL_RST,                    _______, _______, AL_BATT, RM_SPDD, RM_VALD, RM_SPDU
    ),
};
