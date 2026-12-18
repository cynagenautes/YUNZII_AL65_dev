// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * The LEDs: one WS2812 chain of 153, the 68 key LEDs first, then the 85
 * under the case. The keys and the underglow light up separately (issue
 * #15), as in the vendor firmware:
 *
 *   - RGB Matrix draws the keys, rgblight the underglow, both through the
 *     custom drivers below, which only keep the colours here
 *   - al65_lighting_task() puts the two into one frame, draws the
 *     indicators over it and hands it to the WS2812 driver
 *
 * The indicators are drawn here rather than in the RGB Matrix indicator
 * hooks because QMK does not call those while the key lighting is off, and
 * the vendor firmware shows them then too.
 *
 * A frame is only sent when something in it changed (issue #9), once RGB
 * Matrix or rgblight has finished drawing (their driver's flush; RGB Matrix
 * draws a frame over several passes of the main loop). When it is all dark,
 * the LED power (A7) is switched off.
 */

#include "al65.h"
#include "ws2812.h"

#define KEY_LEDS RGB_MATRIX_LED_COUNT
#define UNDERGLOW_LEDS RGBLIGHT_LED_COUNT
_Static_assert(KEY_LEDS + UNDERGLOW_LEDS == WS2812_LED_COUNT, "the chain is the key LEDs, then the underglow");

#define LED_POWER_PIN A7 // high: power to the LEDs

/* Indicators: the vendor firmware's LEDs and colours */
#define CAPS_LOCK_LED 24 // Caps Lock key
#define WIN_LOCK_LED 21  // left Win key
#define INDICATOR_VAL 144
#define WHITE_KEYS_VAL 60      // AL_WHTE, and the flash before a settings reset
#define WHITE_UNDERGLOW_VAL 28 // AL_WHTE

/*
 * The underglow strip is 85 LEDs long for rgblight's effects, but only the
 * first 80 of the chain follow it: the vendor firmware gave the last five
 * (148-152 of the chain) the colours of underglow LEDs 27, 26, 25, 24 and
 * 24 instead (its edit of rgb_matrix.c). Kept as it was.
 */
static const uint8_t underglow_tail[] = {27, 26, 25, 24, 24};
#define UNDERGLOW_CHAIN_HEAD (UNDERGLOW_LEDS - ARRAY_SIZE(underglow_tail))

typedef struct {
    uint8_t r, g, b;
} pixel_t;

static pixel_t keys[KEY_LEDS];
static pixel_t underglow[UNDERGLOW_LEDS];
static bool    changed;            // a pixel changed since the last frame
static bool    frame_dirty = true; // and its effect finished drawing

bool    al65_led_white;
uint8_t al65_led_reset_flash = AL65_RESET_FLASH_NONE;

static bool suspended;

static void set_pixel(pixel_t *p, uint8_t r, uint8_t g, uint8_t b) {
    if (p->r != r || p->g != g || p->b != b) {
        p->r        = r;
        p->g        = g;
        p->b    = b;
        changed = true;
    }
}

/* ---- RGB Matrix: the key LEDs ---- */

static void keys_init(void) {
    ws2812_init();
}

static void keys_set_color(int index, uint8_t r, uint8_t g, uint8_t b) {
    if (index >= 0 && index < KEY_LEDS) {
        set_pixel(&keys[index], r, g, b);
    }
}

static void keys_set_color_all(uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < KEY_LEDS; i++) {
        set_pixel(&keys[i], r, g, b);
    }
}

/* Drawing done: al65_lighting_task() sends the frame if it changed. */
static void drawn(void) {
    if (changed) {
        changed     = false;
        frame_dirty = true;
    }
}

static void keys_flush(void) {
    drawn();
}

const rgb_matrix_driver_t rgb_matrix_driver = {
    .init          = keys_init,
    .set_color     = keys_set_color,
    .set_color_all = keys_set_color_all,
    .flush         = keys_flush,
};

/* ---- rgblight: the underglow ---- */

static void underglow_init(void) {}

static void underglow_set_color(int index, uint8_t r, uint8_t g, uint8_t b) {
    if (index >= 0 && index < UNDERGLOW_LEDS) {
        set_pixel(&underglow[index], r, g, b);
    }
}

static void underglow_set_color_all(uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < UNDERGLOW_LEDS; i++) {
        set_pixel(&underglow[i], r, g, b);
    }
}

static void underglow_flush(void) {
    drawn();
}

const rgblight_driver_t rgblight_driver = {
    .init          = underglow_init,
    .set_color     = underglow_set_color,
    .set_color_all = underglow_set_color_all,
    .flush         = underglow_flush,
};

/* ---- The frame ---- */

/* Everything the indicators depend on, to notice when they change. */
typedef struct {
    bool    caps_lock, win_lock, white, suspended;
    uint8_t reset_flash;
    bool    host_led; // the wireless host's LED (wireless.c)
    uint8_t host_led_index;
    pixel_t host_led_color;
} overlay_t;

static overlay_t current_overlay(void) {
    /* Caps Lock and Win Lock only show while the host can be reached */
    bool      host = al65_host_reachable();
    overlay_t o    = {
           .caps_lock   = host && host_keyboard_led_state().caps_lock,
           .win_lock    = host && keymap_config.no_gui,
           .white       = al65_led_white,
           .reset_flash = al65_led_reset_flash,
           .suspended   = suspended,
    };
    pixel_t *c = &o.host_led_color;
    o.host_led = al65_wireless_indicator(&o.host_led_index, &c->r, &c->g, &c->b);
    return o;
}

static pixel_t key_pixel(const overlay_t *o, uint8_t i) {
    pixel_t p = keys[i];
    if (o->host_led && i == o->host_led_index) {
        p = o->host_led_color;
    }
    if (o->caps_lock && i == CAPS_LOCK_LED) {
        p = (pixel_t){INDICATOR_VAL, INDICATOR_VAL, INDICATOR_VAL};
    }
    if (o->win_lock && i == WIN_LOCK_LED) {
        p = (pixel_t){INDICATOR_VAL, INDICATOR_VAL, INDICATOR_VAL};
    }
    if (o->reset_flash != AL65_RESET_FLASH_NONE) {
        p = o->reset_flash == AL65_RESET_FLASH_LIT ? (pixel_t){WHITE_KEYS_VAL, WHITE_KEYS_VAL, WHITE_KEYS_VAL} : (pixel_t){0, 0, 0};
    }
    if (o->white) {
        p = (pixel_t){WHITE_KEYS_VAL, WHITE_KEYS_VAL, WHITE_KEYS_VAL};
    }
    return p;
}

static pixel_t underglow_pixel(const overlay_t *o, uint8_t i) {
    pixel_t p = i < UNDERGLOW_CHAIN_HEAD ? underglow[i] : underglow[underglow_tail[i - UNDERGLOW_CHAIN_HEAD]];
    if (o->white) {
        p = (pixel_t){WHITE_UNDERGLOW_VAL, WHITE_UNDERGLOW_VAL, WHITE_UNDERGLOW_VAL};
    }
    return p;
}

static void send_frame(const overlay_t *o) {
    bool lit = false;
    for (uint8_t i = 0; i < WS2812_LED_COUNT; i++) {
        pixel_t p = {0, 0, 0};
        if (!o->suspended) {
            p = i < KEY_LEDS ? key_pixel(o, i) : underglow_pixel(o, i - KEY_LEDS);
        }
        lit |= p.r || p.g || p.b;
        ws2812_set_color(i, p.r, p.g, p.b);
    }
    ws2812_flush();
    gpio_write_pin(LED_POWER_PIN, lit);
}

void al65_lighting_task(void) {
    static overlay_t last;
    overlay_t        o = current_overlay();
    if (frame_dirty || memcmp(&o, &last, sizeof(o)) != 0) {
        frame_dirty = false;
        last        = o;
        send_frame(&o);
    }
}

/* USB suspend (the PC asleep): all dark, as in the vendor firmware. The
 * effects keep running and show again on wake-up. */
void suspend_power_down_kb(void) {
    suspended = true;
    al65_lighting_task();
    suspend_power_down_user();
}

void suspend_wakeup_init_kb(void) {
    suspended = false;
    suspend_wakeup_init_user();
}

/* RM_TOGG switches the key lighting and the underglow together, on if
 * both are off, off otherwise (the vendor's RGB_TOG). */
bool al65_lighting_toggle(void) {
    if (rgb_matrix_is_enabled() || rgblight_is_enabled()) {
        rgb_matrix_disable();
        rgblight_disable();
    } else {
        rgb_matrix_enable();
        rgblight_enable();
    }
    return false;
}
