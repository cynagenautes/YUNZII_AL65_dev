// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

/*
 * USB, Bluetooth or 2.4 GHz, as the mode switch says, and the wireless
 * module behind the last two (module.c). Behaviour from the vendor firmware
 * (keyboards/smart_kb16/mk650/mk650.c):
 *
 *   - mode switch: PC15 low = Bluetooth, PC14 low = 2.4 GHz, both high = USB.
 *     Bluetooth and 2.4 GHz both reach QMK as its Bluetooth host; the module
 *     knows which (mode 1-3 or 4).
 *   - entering Bluetooth starts the module on the last Bluetooth host
 *     (saved), 2.4 GHz on mode 4, USB stops it
 *   - Fn+Q/W/E on Bluetooth: another host starts it on that one; held 3 s,
 *     pair a new device there. Fn+R on 2.4 GHz held 3 s: pair the dongle.
 *   - the key of the host (Q blue, W yellow, E red, R green for 2.4 GHz)
 *     blinks while connecting (slowly) or pairing (fast), and stays lit
 *     for 3 s once connected
 *   - while connected and sent nothing else, five wake-up bytes every 8 s
 *     keep the module awake, for as long as the keyboard would stay awake
 *     (10 minutes since the last key, or since sleep.c last saw a key held
 *     down)
 *
 * The battery level on Bluetooth is battery_monitor.c's, the sleep modes
 * and their time-outs sleep.c's.
 */

#include "al65.h"
#include "module.h"
#include "connection.h"
#include "raw_hid.h"

#define BT_MODE_PIN C15  // low: Bluetooth
#define PRF_MODE_PIN C14 // low: 2.4 GHz
#define SWITCH_SETTLE_MS 20

#define LONG_PRESS_MS 3000
#define CONNECTED_LED_MS 3000
#define KEEPALIVE_MS 8000
#define KEEPALIVES (AL65_IDLE_SLEEP_MS / KEEPALIVE_MS + 1) // until the first-level sleep

static uint8_t         mode = AL65_MODE_NONE;
static enum link_state link;
static uint32_t        link_since;

/* ---- Saved: the Bluetooth host last used, pairing after a reset ----
 *
 * A settings reset (AL_RST, or any eeconfig_init()) keeps the Bluetooth
 * host, and one made while pairing pairs again once the keyboard is back,
 * as the vendor firmware does (eeconfig_init_kb() keeping last_ble_mode and
 * higher_blink_flag, communicate_mode_toggle()). QMK erases the settings
 * before it fills in this block, so they come from a copy kept here. */

typedef struct {
    uint8_t bt_host;          // 1-3
    uint8_t pair_after_reset; // 1: reset while pairing, pair at the next start
} al65_saved_t;
_Static_assert(sizeof(al65_saved_t) <= EECONFIG_KB_DATA_SIZE, "fits the kb datablock");

static al65_saved_t saved;
static bool         saved_loaded;

static al65_saved_t *saved_data(void) {
    if (!saved_loaded) {
        saved_loaded = true;
        eeconfig_read_kb_datablock(&saved, 0, sizeof(saved));
    }
    return &saved;
}

static void save(void) {
    eeconfig_update_kb_datablock(saved_data(), 0, sizeof(saved));
}

static uint8_t saved_bt_host(void) {
    uint8_t host = saved_data()->bt_host;
    return host >= MODULE_BT1 && host <= MODULE_BT3 ? host : MODULE_BT1;
}

static void save_bt_host(uint8_t host) {
    saved_data()->bt_host = host;
    save();
}

/* QMK's settings reset: the defaults, but the same Bluetooth host */
void eeconfig_init_kb_datablock(void) {
    al65_saved_t s = {
        .bt_host          = saved_loaded ? saved.bt_host : 0,
        .pair_after_reset = link == LINK_PAIRING,
    };
    saved        = s;
    saved_loaded = true;
    save();
}

/* ---- Mode switch ---- */

static uint8_t read_switch(void) {
    if (!gpio_read_pin(BT_MODE_PIN)) return AL65_MODE_BT;
    if (!gpio_read_pin(PRF_MODE_PIN)) return AL65_MODE_24G;
    return AL65_MODE_USB;
}

static void set_link(enum link_state l) {
    link       = l;
    link_since = timer_read32();
}

/* The host key (AL_BT1-3, AL_24G) that is down, for its long press */
static uint16_t held_key;
static uint32_t held_since;

static void enter_mode(uint8_t m) {
    mode     = m;
    held_key = 0; // its long press was for the mode left (issue #45)
    if (saved_data()->pair_after_reset) {
        saved.pair_after_reset = false; // once, whatever the mode (vendor)
        save();
        if (m == AL65_MODE_BT || m == AL65_MODE_24G) {
            module_pair(m == AL65_MODE_BT ? saved_bt_host() : MODULE_24G);
            set_link(LINK_PAIRING);
            connection_set_host_noeeprom(CONNECTION_HOST_BLUETOOTH);
            return;
        }
    }
    switch (m) {
        case AL65_MODE_USB:
            module_stop();
            set_link(LINK_OFF);
            connection_set_host_noeeprom(CONNECTION_HOST_USB);
            break;
        case AL65_MODE_BT:
            module_start(saved_bt_host());
            set_link(LINK_CONNECTING);
            connection_set_host_noeeprom(CONNECTION_HOST_BLUETOOTH);
            break;
        case AL65_MODE_24G:
            module_start(MODULE_24G);
            set_link(LINK_CONNECTING);
            connection_set_host_noeeprom(CONNECTION_HOST_BLUETOOTH);
            break;
    }
}

static uint8_t  switch_pending = AL65_MODE_NONE; // the switch, as last read
static uint32_t switch_pending_since;             // and since when

static void switch_task(void) {
    uint8_t now = read_switch();
    if (now != switch_pending) {
        switch_pending       = now;
        switch_pending_since = timer_read32();
    } else if (now != mode && timer_elapsed32(switch_pending_since) >= SWITCH_SETTLE_MS) {
        enter_mode(now);
    }
}

/* The switch has said m for SWITCH_SETTLE_MS: neither moving nor bouncing */
static bool switch_settled_on(uint8_t m) {
    return switch_pending == m && timer_elapsed32(switch_pending_since) >= SWITCH_SETTLE_MS;
}

uint8_t al65_mode(void) {
    return mode;
}

/* After the second-level sleep: start over from the switch position */
void al65_wireless_restart(void) {
    mode = AL65_MODE_NONE;
}

/* ---- Link ---- */

static uint32_t keepalive_timer;
static uint8_t  keepalives;

void module_connection_changed(bool connected) {
    if (connected) {
        set_link(LINK_CONNECTED);
        keepalive_timer = timer_read32();
        keepalives      = 0;
    } else if (link == LINK_CONNECTED) {
        set_link(LINK_CONNECTING); // the module tries to get it back
    }
}

/* As the vendor firmware: a connection, a wake-up and every report put the
 * next keep-alive 8 s off (smart_ble.c, mk650.c), here a key (QMK's activity
 * time) for a report. And what starts sleep.c's 10 minutes over starts the
 * count over: also a key held down when they ran out (issue #43), which
 * sends nothing and so leaves the 8 s where they were, as the vendor's
 * key_pressd_update_heartbeat_time(). Put off there too, the bytes came
 * 16 s apart. */
static void keepalive_task(void) {
    static uint32_t last_activity, last_idle_since;
    if (link != LINK_CONNECTED) return;
    if (last_input_activity_time() != last_activity) {
        last_activity   = last_input_activity_time();
        keepalive_timer = timer_read32();
    }
    if (al65_idle_since != last_idle_since) {
        last_idle_since = al65_idle_since;
        keepalives      = 0;
    }
    if (keepalives < KEEPALIVES && timer_elapsed32(keepalive_timer) >= KEEPALIVE_MS) {
        keepalive_timer = timer_read32();
        keepalives++;
        module_keepalive();
    }
}

/* After the first-level sleep, woken by anything: 8 s from now, as many as
 * fit in the 10 minutes, as the vendor firmware (mk650.c) */
void al65_keepalive_restart(void) {
    keepalive_timer = timer_read32();
    keepalives      = 0;
}

enum link_state al65_link(void) {
    return link;
}

uint32_t al65_link_elapsed(void) {
    return timer_elapsed32(link_since);
}

bool al65_host_reachable(void) {
    return mode == AL65_MODE_USB || link == LINK_CONNECTED;
}

/* ---- Host keys: Fn+Q/W/E (AL_BT1-3) and Fn+R (AL_24G) ---- */

bool al65_wireless_key(uint16_t keycode, bool pressed) {
    bool ours = (mode == AL65_MODE_BT && keycode >= AL_BT1 && keycode <= AL_BT3) || (mode == AL65_MODE_24G && keycode == AL_24G);
    /* Released: no long press any more, whatever the switch says by now */
    if (!pressed && keycode == held_key) {
        held_key = 0;
    }
    if (!ours) {
        return false;
    }
    if (!pressed) {
        return true;
    }
    if (keycode != AL_24G) {
        uint8_t host = MODULE_BT1 + (keycode - AL_BT1);
        if (host != saved_bt_host()) {
            save_bt_host(host);
            module_start(host);
            set_link(LINK_CONNECTING);
        }
    }
    held_key   = keycode;
    held_since = timer_read32();
    return true;
}

static void long_press_task(void) {
    if (!held_key || timer_elapsed32(held_since) < LONG_PRESS_MS) {
        return;
    }
    /* Not while the switch moves or bounces: not in the mode that may be
     * about to be left. Once it has settled, on another mode enter_mode()
     * has forgotten the key, back on this one it pairs (issue #45). Looked
     * at only once the 3 s are up. */
    if (!switch_settled_on(mode)) {
        return;
    }
    module_pair(held_key == AL_24G ? MODULE_24G : MODULE_BT1 + (held_key - AL_BT1));
    set_link(LINK_PAIRING);
    held_key = 0;
}

/* ---- The host key's LED ---- */

bool al65_wireless_indicator(uint8_t *led, uint8_t *r, uint8_t *g, uint8_t *b) {
    static const struct {
        uint8_t led, r, g, b;
    } host_led[] = {
        [MODULE_BT1] = {51, 0, 0, 144},   // Q, blue
        [MODULE_BT2] = {50, 144, 144, 0}, // W, yellow
        [MODULE_BT3] = {49, 144, 0, 0},   // E, red
        [MODULE_24G] = {48, 0, 144, 0},   // R, green
    };
    if (mode != AL65_MODE_BT && mode != AL65_MODE_24G) return false;

    uint32_t t  = timer_elapsed32(link_since);
    bool     on = false;
    switch (link) {
        case LINK_CONNECTING: // 1 s period, lit for the last 400 ms
            on = t % 1000 >= 600;
            break;
        case LINK_PAIRING: // 400 ms period, lit for the last 100 ms
            on = t % 400 >= 300;
            break;
        case LINK_CONNECTED:
            if (t >= CONNECTED_LED_MS) return false;
            on = true;
            break;
        default:
            return false;
    }
    uint8_t host = mode == AL65_MODE_24G ? MODULE_24G : saved_bt_host();
    *led         = host_led[host].led;
    *r           = on ? host_led[host].r : 0;
    *g           = on ? host_led[host].g : 0;
    *b           = on ? host_led[host].b : 0;
    return true;
}

/* ---- QMK's Bluetooth driver (BLUETOOTH_DRIVER = custom) ---- */

void send_raw_hid(uint8_t *data, uint8_t length); // usb_main.c

void bluetooth_init(void) {
    module_init();
}

void bluetooth_task(void) {
    switch_task();
    module_task();
    long_press_task();
    keepalive_task();
}

bool bluetooth_is_connected(void) {
    return module_is_connected();
}

bool bluetooth_can_send_nkro(void) {
    return true;
}

uint8_t bluetooth_keyboard_leds(void) {
    return module_host_leds();
}

void bluetooth_send_keyboard(report_keyboard_t *report) {
    module_send_keyboard(report);
}

void bluetooth_send_nkro(report_nkro_t *report) {
    module_send_nkro(report);
}

void bluetooth_send_mouse(report_mouse_t *report) {
    module_send_mouse(report);
}

void bluetooth_send_consumer(uint16_t usage) {
    module_send_extra(REPORT_ID_CONSUMER, usage);
}

void bluetooth_send_system(uint16_t usage) {
    module_send_extra(REPORT_ID_SYSTEM, usage);
}

/* VIA keeps working over the USB cable while the switch is on a wireless
 * mode, as in the vendor firmware. */
void bluetooth_send_raw_hid(uint8_t *data, uint8_t length) {
    send_raw_hid(data, length);
}

/* ---- Firmware update of the module from the vendor's tool (issue #8) ----
 *
 * As the vendor firmware: the tool's raw HID packets that start with 0x0A
 * (VIA's EEPROM reset command, which they shadow) go to the module, in any
 * mode; the module's answers go back to the tool in USB mode only. */

bool via_command_kb(uint8_t *data, uint8_t length) {
    return length == MODULE_RELAY_PACKET && module_relay_to_module(data);
}

void module_relay_from_module(const uint8_t *payload, uint8_t len) {
    if (mode != AL65_MODE_USB) return;
    uint8_t packet[MODULE_RELAY_PACKET];
    module_relay_packet(payload, len, packet);
    raw_hid_send(packet, sizeof(packet));
}
