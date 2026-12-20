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
 * A frame is sent when what it shows has changed (issues #9, #39), and
 * that is looked for where it is cheap:
 *
 *   - when RGB Matrix or rgblight has finished drawing a frame (their
 *     driver's flush), it is compared with the last one of that part: the
 *     keys every 16 ms, the underglow at its effect's own pace (20 ms for
 *     the default rainbow swirl). The vendor firmware sent the underglow
 *     only with the keys, so it showed at 16 / 32 ms steps; here each part
 *     shows when it is drawn
 *   - the indicators are looked at once a millisecond, all in one place
 *     (current_overlay()), so that a key held for a few milliseconds
 *     (AL_WHTE, AL_BATT) still shows and none of them has to say that it
 *     changed
 *
 * Two earlier ways cost more: looking at the indicators on every pass of
 * the main loop (about 7,900 a second), and sending every frame drawn
 * whether it differed or not: making a frame and turning it into the
 * WS2812 driver's PWM buffer takes about 45,000 instructions, comparing a
 * part a few hundred.
 *
 * Each part is drawn into its own buffer (keys_drawing, underglow_drawing)
 * and a finished frame is copied to the one frames are made from (keys,
 * underglow). RGB Matrix draws a frame over several passes of the main
 * loop: a frame sent meanwhile, for the underglow, is made from the last
 * whole key frame, not a half-drawn one. rgblight draws a frame in one
 * call today; the underglow is kept the same way so that this does not
 * rest on it. That is as far as it goes: the WS2812 driver streams its
 * PWM buffer to the chain all the time (circular DMA) and is rewritten
 * under it, so the chain can still get one pass (about 5 ms) with part of
 * the old frame and part of the new (issue #41).
 *
 * When it is all dark, the LED power (A7) is switched off.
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
#define CHARGE_LED 0           // space bar: green for 5 s once charging, red blink when low
#define CHARGE_LED_MS 5000
#define BATTERY_FIRST_LED 54 // 1 on the number row: the level in tens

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

static pixel_t  keys_drawing[KEY_LEDS]; // RGB Matrix draws here
static pixel_t  keys[KEY_LEDS];         // its last finished frame
static pixel_t  underglow_drawing[UNDERGLOW_LEDS]; // rgblight draws here
static pixel_t  underglow[UNDERGLOW_LEDS];         // its last finished frame
static bool     frame_due = true; // a part or an indicator changed: send a frame

bool    al65_led_white;
uint8_t al65_led_reset_flash = AL65_RESET_FLASH_NONE;
bool    al65_led_battery_query;

static bool suspended;

static void set_pixel(pixel_t *p, uint8_t r, uint8_t g, uint8_t b) {
    *p = (pixel_t){r, g, b};
}

/* ---- RGB Matrix: the key LEDs ---- */

static void keys_init(void) {
    ws2812_init();
}

static void keys_set_color(int index, uint8_t r, uint8_t g, uint8_t b) {
    if (index >= 0 && index < KEY_LEDS) {
        set_pixel(&keys_drawing[index], r, g, b);
    }
}

static void keys_set_color_all(uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < KEY_LEDS; i++) {
        set_pixel(&keys_drawing[i], r, g, b);
    }
}

/* A frame finished: if it differs from the last one, al65_lighting_task()
 * sends a frame on this pass. */
static void keys_flush(void) {
    if (memcmp(keys, keys_drawing, sizeof(keys)) != 0) {
        memcpy(keys, keys_drawing, sizeof(keys));
        frame_due = true;
    }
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
        set_pixel(&underglow_drawing[index], r, g, b);
    }
}

static void underglow_set_color_all(uint8_t r, uint8_t g, uint8_t b) {
    for (int i = 0; i < UNDERGLOW_LEDS; i++) {
        set_pixel(&underglow_drawing[i], r, g, b);
    }
}

static void underglow_flush(void) {
    if (memcmp(underglow, underglow_drawing, sizeof(underglow)) != 0) {
        memcpy(underglow, underglow_drawing, sizeof(underglow));
        frame_due = true;
    }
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
    bool    battery_low, low_blink_on, charging_led;
    uint8_t battery_query; // 0, or the level shown + 1 while AL_BATT is held
    bool    host_led; // the wireless host's LED (wireless.c)
    uint8_t host_led_index;
    pixel_t host_led_color;
} overlay_t;
_Static_assert(sizeof(overlay_t) == 14, "no padding: two of them are compared with memcmp");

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

    static uint32_t charging_since;
    static bool     was_charging;
    bool            charging = al65_battery_charge() == BATTERY_CHARGING;
    if (charging && !was_charging) charging_since = timer_read32();
    was_charging   = charging;
    o.charging_led = charging && timer_elapsed32(charging_since) < CHARGE_LED_MS;
    o.battery_low  = al65_battery_low();
    o.low_blink_on = o.battery_low && timer_read32() % 400 >= 300; // 100 ms of 400
    if (al65_led_battery_query && al65_battery_charge() == BATTERY_NOT_CHARGING) {
        o.battery_query = al65_battery_level() + 1;
    }
    return o;
}

static pixel_t key_pixel(const overlay_t *o, uint8_t i) {
    pixel_t p = keys[i];
    if (o->battery_low) {
        p = (pixel_t){0, 0, 0}; // the lighting is off on a low battery
    }
    if (o->battery_query) { // the level in tens on 1..0, red / yellow / green
        uint8_t level = o->battery_query - 1;
        uint8_t n     = level ? (level - 1) / 10 + 1 : 1;
        p             = (pixel_t){0, 0, 0};
        if (i >= BATTERY_FIRST_LED && i < BATTERY_FIRST_LED + n) {
            p = level <= 30 ? (pixel_t){INDICATOR_VAL, 0, 0} : level <= 70 ? (pixel_t){INDICATOR_VAL, INDICATOR_VAL, 0} : (pixel_t){0, INDICATOR_VAL, 0};
        }
    }
    if (o->host_led && i == o->host_led_index) {
        p = o->host_led_color;
    }
    if (o->caps_lock && i == CAPS_LOCK_LED) {
        p = (pixel_t){INDICATOR_VAL, INDICATOR_VAL, INDICATOR_VAL};
    }
    if (o->win_lock && i == WIN_LOCK_LED) {
        p = (pixel_t){INDICATOR_VAL, INDICATOR_VAL, INDICATOR_VAL};
    }
    if (i == CHARGE_LED && o->charging_led) {
        p = (pixel_t){0, INDICATOR_VAL, 0};
    }
    if (i == CHARGE_LED && o->battery_low) {
        p = o->low_blink_on ? (pixel_t){INDICATOR_VAL, 0, 0} : (pixel_t){0, 0, 0};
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
    if (o->battery_low) {
        p = (pixel_t){0, 0, 0};
    }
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

static overlay_t indicators; // as the last frame shows them

/* Look at the indicators, and send a frame if they or a part changed: one
 * frame at most, whatever changed. */
static void update(void) {
    overlay_t o = current_overlay();
    if (memcmp(&o, &indicators, sizeof(o)) != 0) {
        indicators = o;
        frame_due  = true;
    }
    if (frame_due) {
        frame_due = false;
        send_frame(&indicators);
    }
}

/* Once a millisecond for the indicators, and on the pass a part finished
 * drawing (the frame then also carries the indicators as they are now). */
void al65_lighting_task(void) {
    static uint16_t looked;
    uint16_t        now = timer_read();
    if (frame_due || now != looked) {
        looked = now;
        update();
    }
}

/* The keyboard or the PC sleeps (sleep.c): all dark and the LED power
 * off, as in the vendor firmware. The effects keep their state and show
 * again on wake-up. */
void al65_lighting_sleep(bool sleeping) {
    suspended = sleeping;
    frame_due = true;
    update(); // the dark frame, and A7 low, now: the main loop may stop next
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
