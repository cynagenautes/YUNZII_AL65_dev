/* Host tests for keyboards/smart_kb16/smart_ble.c: the UART protocol between
 * the MCU and the wireless (BT / 2.4G) module.
 *
 * smart_ble.c is compiled unchanged. Each test drives it through the QMK host
 * driver it registers (the same entry points QMK calls) and checks the bytes
 * it writes to the module, or feeds the bytes the module would send.
 */
#include <stdint.h>

#include "check.h"
#include "fakes.h"
#include "smart_ble.h"

/* globals defined in smart_ble.c */
extern bool           wireless_connected;
extern bool           first_sleep_flag;
extern bool           suspend;
extern uint32_t       last_wireless_mode;
extern enum kb_mode_t kb_mode;
extern uint8_t        ble_led_state;
void                  smart_ble_startup(void);

_Static_assert(sizeof(MyVariables) == 6, "kb datablock is EECONFIG_KB_DATA_SIZE (6) bytes");
_Static_assert(sizeof(report_keyboard_t) == 8, "6KRO report: mods, reserved, 6 keys");
_Static_assert(sizeof(report_nkro_t) == 32, "NKRO report: id, mods, 30 bitmap bytes");
_Static_assert(sizeof(report_mouse_t) == 6, "mouse report on the shared endpoint: id, buttons, x, y, v, h");
_Static_assert(sizeof(report_extra_t) == 3, "consumer/system report: id, usage");
/* (sizes read from the firmware ELF with gdb: 6KRO 8, NKRO 32, mouse 6,
 * extra 3, MyVariables 6) */

static host_driver_t *drv(void) {
    return (host_driver_t *)fake_host_driver;
}

static void setup(bool connected) {
    fake_uart_reset();
    smart_ble_startup();
    wireless_connected = connected;
    first_sleep_flag   = false;
    kb_mode            = KB_MODE_BLE;
    last_wireless_mode = 1;
    fake_raw_hid_count = 0;
}

/* Feed bytes from the module and let the LED/state parser consume them. */
static uint8_t module_says(const uint8_t *bytes, size_t len) {
    fake_uart_rx_push(bytes, len);
    uint8_t leds = 0;
    while (fake_uart_rx_pending()) leds = drv()->keyboard_leds();
    return leds;
}
#define MODULE_SAYS(...) module_says((const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))

static void nkro_set(report_nkro_t *r, uint8_t usage) {
    r->bits[usage / 8] |= 1 << (usage % 8);
}

/* ---- keyboard / NKRO reports ------------------------------------------- */

static void test_keyboard_not_sent_while_disconnected(void) {
    setup(false);
    report_keyboard_t r = {.keys = {0x04}};
    drv()->send_keyboard(&r);
    CHECK_EQ(fake_uart_tx_len, 0);
}

static void test_keyboard_frame(void) {
    setup(true);
    report_keyboard_t r = {.mods = 0x02, .keys = {0x04, 0x05}};
    drv()->send_keyboard(&r);
    const uint8_t exp[] = {0x55, 0x09, 0x01, 0x02, 0x00, 0x04, 0x05, 0, 0, 0, 0};
    CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, exp, sizeof(exp));
}

static void test_nkro_frame_is_0x12_bytes(void) {
    setup(true);
    report_nkro_t r = {.report_id = 0x06, .mods = 0x01};
    nkro_set(&r, 0x04); /* A */
    nkro_set(&r, 0x77); /* last usage the host-side NKRO bitmap covers */
    drv()->send_nkro(&r);

    uint8_t exp[2 + 0x12] = {0x55, 0x12};
    memcpy(exp + 2, &r, 0x12);
    /* keys below 0x78 only: no extra 6KRO frame */
    CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, exp, sizeof(exp));
}

static void test_nkro_high_keys_go_in_a_6kro_frame(void) {
    setup(true);
    report_nkro_t r = {.report_id = 0x06, .mods = 0x02};
    nkro_set(&r, 0x90); /* KC_LNG1 */
    drv()->send_nkro(&r);

    uint8_t exp[2 + 0x12 + 11] = {0x55, 0x12};
    memcpy(exp + 2, &r, 0x12);
    /* then the 6KRO frame: no mods, key 0x90 */
    const uint8_t kb[] = {0x55, 0x09, 0x01, 0x00, 0x00, 0x90, 0, 0, 0, 0, 0};
    memcpy(exp + 2 + 0x12, kb, sizeof(kb));
    CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, exp, sizeof(exp));

    /* same set of high keys again: NKRO frame only */
    fake_uart_reset();
    drv()->send_nkro(&r);
    CHECK_EQ(fake_uart_tx_len, 2 + 0x12);

    /* release: NKRO frame, then an empty 6KRO frame */
    fake_uart_reset();
    report_nkro_t none = {.report_id = 0x06};
    drv()->send_nkro(&none);
    const uint8_t rel[] = {0x55, 0x09, 0x01, 0, 0, 0, 0, 0, 0, 0, 0};
    CHECK_EQ(fake_uart_tx_len, 2 + 0x12 + sizeof(rel));
    CHECK_BYTES(fake_uart_tx + 2 + 0x12, fake_uart_tx_len - 2 - 0x12, rel, sizeof(rel));
}

static void test_nkro_0x78_is_first_6kro_usage(void) {
    setup(true);
    report_nkro_t r = {.report_id = 0x06};
    nkro_set(&r, 0x78);
    drv()->send_nkro(&r);
    CHECK_EQ(fake_uart_tx_len, 2 + 0x12 + 11);
    CHECK_EQ(fake_uart_tx[2 + 0x12 + 5], 0x78);

    report_nkro_t none = {.report_id = 0x06};
    drv()->send_nkro(&none);
}

static void test_nkro_more_than_6_high_keys(void) {
    setup(true);
    report_nkro_t r = {.report_id = 0x06};
    for (uint8_t u = 0x87; u <= 0x8F; u++) nkro_set(&r, u); /* KC_INT1..INT9 */
    drv()->send_nkro(&r);
    const uint8_t kb[] = {0x55, 0x09, 0x01, 0, 0, 0x87, 0x88, 0x89, 0x8A, 0x8B, 0x8C};
    CHECK_BYTES(fake_uart_tx + 2 + 0x12, fake_uart_tx_len - 2 - 0x12, kb, sizeof(kb));

    report_nkro_t none = {.report_id = 0x06};
    drv()->send_nkro(&none);
}

static void test_nkro_not_sent_while_disconnected(void) {
    setup(false);
    report_nkro_t r = {.report_id = 0x06};
    nkro_set(&r, 0x90);
    drv()->send_nkro(&r);
    CHECK_EQ(fake_uart_tx_len, 0);
}

/* ---- consumer / mouse --------------------------------------------------- */

static void test_extra_frame(void) {
    setup(true);
    report_extra_t r = {.report_id = 3, .usage = 0x00E9}; /* volume up */
    drv()->send_extra(&r);
    const uint8_t exp[] = {0x55, 0x03, 0x03, 0xE9, 0x00};
    CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, exp, sizeof(exp));
}

static void test_mouse_button(void) {
    setup(true);
    report_mouse_t r = {.report_id = 2, .buttons = 1};
    drv()->send_mouse(&r);
    const uint8_t exp[] = {0x55, sizeof(report_mouse_t), 0x02, 0x01, 0, 0, 0, 0};
    CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, exp, sizeof(exp));
    report_mouse_t up = {.report_id = 2};
    drv()->send_mouse(&up);
}

static void test_mouse_movement(void) {
    setup(true);
    report_mouse_t r = {.report_id = 2, .x = 5};
    drv()->send_mouse(&r);
    /* ap2_ble_mouse() calls has_mouse_report_changed(last, new) with the
     * arguments swapped (QMK's signature is (new, old)), so a move that
     * starts with no button held is seen as "unchanged" and dropped. */
    KNOWN_BUG(fake_uart_tx_len == 2 + sizeof(report_mouse_t), "mouse movement from rest is never sent over BT/2.4G (has_mouse_report_changed arguments swapped)");

    fake_uart_reset();
    report_mouse_t wheel = {.report_id = 2, .v = 1};
    drv()->send_mouse(&wheel);
    KNOWN_BUG(fake_uart_tx_len == 2 + sizeof(report_mouse_t), "mouse wheel from rest is never sent over BT/2.4G (same cause)");
}

/* ---- waking the module -------------------------------------------------- */

static void test_wakeup_before_first_report(void) {
    setup(true);
    MyVariables v = {.eeconfig_last_wireless_mode = 2};
    memcpy(fake_kb_datablock, &v, sizeof(v));
    first_sleep_flag = true;

    report_keyboard_t r = {.keys = {0x04}};
    drv()->send_keyboard(&r);

    size_t i = 0;
    for (; i < 60; i++) CHECK_EQ(fake_uart_tx[i], 0x00);
    const uint8_t cmd[22] = {0x55, 20, 0x00, 2, 'Y', 'U', 'N', 'Z', 'I', 'I', ' ', 'A', 'L', '6', '5', ' ', 'B', 'T', '2', 0, 0, 0};
    CHECK_BYTES(fake_uart_tx + 60, 22, cmd, sizeof(cmd));
    CHECK_EQ(fake_uart_tx[82], 0x55); /* then the report itself */
    CHECK_EQ(fake_uart_tx_len, 60 + 22 + 11);
    CHECK(!first_sleep_flag);
}

static void test_wakeup_24g_mode_is_4(void) {
    setup(true);
    MyVariables v = {.eeconfig_last_wireless_mode = 4 | 1}; /* 2.4G, last BT slot 1 */
    memcpy(fake_kb_datablock, &v, sizeof(v));
    first_sleep_flag = true;
    report_keyboard_t r = {0};
    drv()->send_keyboard(&r);
    CHECK_EQ(fake_uart_tx[60 + 3], 4);
    CHECK_EQ(fake_uart_tx[60 + 18], '4');
}

/* ---- mode switching ----------------------------------------------------- */

static void test_wireless_start_bt(void) {
    setup(false);
    memset(fake_kb_datablock, 0, sizeof(fake_kb_datablock));
    WIRELESS_START(2);
    CHECK_EQ(last_wireless_mode, 2);
    CHECK_EQ(((MyVariables *)fake_kb_datablock)->eeconfig_last_wireless_mode, 2);
    CHECK_EQ(fake_uart_tx_len, 60 + 22 + 22);
    const uint8_t cmd[22] = {0x55, 20, 0x00, 2, 'Y', 'U', 'N', 'Z', 'I', 'I', ' ', 'A', 'L', '6', '5', ' ', 'B', 'T', '2', 0, 0, 0};
    CHECK_BYTES(fake_uart_tx + 60, 22, cmd, sizeof(cmd));
    CHECK_BYTES(fake_uart_tx + 82, 22, cmd, sizeof(cmd));
    CHECK(!wireless_connected);
}

static void test_wireless_start_24g_keeps_bt_slot(void) {
    setup(false);
    MyVariables v = {.eeconfig_last_wireless_mode = 3};
    memcpy(fake_kb_datablock, &v, sizeof(v));
    WIRELESS_START(4);
    CHECK_EQ(last_wireless_mode, 3 | 4);
    CHECK_EQ(((MyVariables *)fake_kb_datablock)->eeconfig_last_wireless_mode, 3 | 4);
    CHECK_EQ(fake_uart_tx[60 + 3], 4);
}

static void test_wireless_start_out_of_range_is_bt1(void) {
    setup(false);
    WIRELESS_START(9);
    CHECK_EQ(last_wireless_mode, 1);
    CHECK_EQ(fake_uart_tx[60 + 3], 1);
}

static void test_wireless_pair(void) {
    setup(false);
    WIRELESS_PAIR(3);
    CHECK_EQ(fake_uart_tx_len, 60 + 5 + 5);
    const uint8_t pair[] = {0x55, 0x03, 0x00, 0x03, 0x01, 0x55, 0x03, 0x00, 0x03, 0x01};
    CHECK_BYTES(fake_uart_tx + 60, fake_uart_tx_len - 60, pair, sizeof(pair));
}

static void test_wireless_stop(void) {
    setup(true);
    void *ble = fake_host_driver;
    WIRELESS_STOP();
    CHECK(!wireless_connected);
    CHECK(fake_host_driver != ble); /* back to the previous (USB) driver */
    const uint8_t stop[] = {0x55, 0x02, 0x00, 0x00};
    CHECK_EQ(fake_uart_tx_len, 60 + sizeof(stop));
    CHECK_BYTES(fake_uart_tx + 60, fake_uart_tx_len - 60, stop, sizeof(stop));
}

static void test_battery_level_frame(void) {
    setup(true);
    sc_ble_battary(57);
    const uint8_t exp[] = {0x55, 0x02, 0x09, 57};
    CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, exp, sizeof(exp));

    setup(false);
    sc_ble_battary(57);
    CHECK_EQ(fake_uart_tx_len, 0);
}

/* ---- what the module sends ---------------------------------------------- */

static void test_rx_connection_state(void) {
    setup(false);
    last_wireless_mode = 1;
    MODULE_SAYS(0x55, 0x03, 0x00, 0x01, 0x00);
    CHECK(wireless_connected);
    MODULE_SAYS(0x55, 0x03, 0x00, 0x01, 0x01);
    CHECK(!wireless_connected);
    /* another BT slot reporting: ignored */
    MODULE_SAYS(0x55, 0x03, 0x00, 0x02, 0x00);
    CHECK(!wireless_connected);
}

static void test_rx_host_leds(void) {
    setup(true);
    last_wireless_mode = 1;
    uint8_t leds = MODULE_SAYS(0x55, 0x03, 0x01, 0x01, 0x02); /* Caps Lock on */
    CHECK_EQ(leds, 0x02);
    leds = MODULE_SAYS(0x55, 0x03, 0x01, 0x03, 0x00); /* other slot */
    CHECK_EQ(leds, 0x02);
}

static void test_rx_resyncs_after_noise(void) {
    setup(false);
    last_wireless_mode = 1;
    MODULE_SAYS(0x00, 0xFF, 0x55, 0x55, 0x03, 0x00, 0x01, 0x00);
    CHECK(wireless_connected);
    /* bad length, bad command, bad mode: all dropped */
    MODULE_SAYS(0x55, 0x04, 0x00, 0x01, 0x01);
    MODULE_SAYS(0x55, 0x03, 0x07, 0x01, 0x01);
    MODULE_SAYS(0x55, 0x03, 0x00, 0x09, 0x01);
    CHECK(wireless_connected);
}

static void test_rx_24g_and_host_suspend(void) {
    setup(false);
    last_wireless_mode = 4 | 2;
    MODULE_SAYS(0x55, 0x03, 0x00, 0x04, 0x00);
    CHECK(wireless_connected);
    MODULE_SAYS(0x55, 0x03, 0x02, 0x04, 0xAA);
    CHECK(suspend);
    MODULE_SAYS(0x55, 0x03, 0x02, 0x04, 0xBB);
    CHECK(!suspend);
    /* suspend notices only count on 2.4G */
    last_wireless_mode = 2;
    MODULE_SAYS(0x55, 0x03, 0x02, 0x04, 0xAA);
    CHECK(!suspend);
}

/* ---- module firmware update, relayed to the PC over raw HID ------------- */

static void module_update_says(const uint8_t *bytes, size_t len) {
    fake_uart_rx_push(bytes, len);
    while (fake_uart_rx_pending()) Module_UpdataHandle();
}
#define MODULE_UPDATE_SAYS(...) module_update_says((const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))

static void test_module_update_relay(void) {
    setup(false);
    kb_mode = KB_MODE_USB;
    MODULE_UPDATE_SAYS(0x55, 0x05, 0x0A, 0x11, 0x22, 0x33, 0x44);
    CHECK_EQ(fake_raw_hid_count, 1);
    CHECK_EQ(fake_raw_hid_len, 64);
    const uint8_t payload[] = {0x0A, 0x11, 0x22, 0x33, 0x44};
    CHECK_BYTES(fake_raw_hid, 5, payload, 5);
    for (int i = 5; i < 64 - 5; i++) CHECK_EQ(fake_raw_hid[i], 0xFF);
    /* the comment says every remaining byte is 0xFF, but the loop stops at
     * 64 - len, so the last len bytes stay 0x00 */
    KNOWN_BUG(fake_raw_hid[63] == 0xFF, "module update relay: last <len> bytes of the 64-byte raw HID packet are 0x00, not 0xFF padding");

    /* not a module-update command, or too long: nothing relayed */
    MODULE_UPDATE_SAYS(0x55, 0x05, 0x01, 0x11, 0x22, 0x33, 0x44);
    MODULE_UPDATE_SAYS(0x55, 0x21, 0x0A);
    CHECK_EQ(fake_raw_hid_count, 1);
}

static void test_module_update_only_on_usb(void) {
    setup(false);
    kb_mode = KB_MODE_BLE;
    fake_uart_rx_push((const uint8_t[]){0x55, 0x02, 0x0A, 0x01}, 4);
    Module_UpdataHandle();
    CHECK_EQ(fake_uart_rx_pending(), 4); /* left for the BT/2.4G parser */
    CHECK_EQ(fake_raw_hid_count, 0);
}

int main(void) {
    RUN(test_keyboard_not_sent_while_disconnected);
    RUN(test_keyboard_frame);
    RUN(test_nkro_frame_is_0x12_bytes);
    RUN(test_nkro_high_keys_go_in_a_6kro_frame);
    RUN(test_nkro_0x78_is_first_6kro_usage);
    RUN(test_nkro_more_than_6_high_keys);
    RUN(test_nkro_not_sent_while_disconnected);
    RUN(test_extra_frame);
    RUN(test_mouse_button);
    RUN(test_mouse_movement);
    RUN(test_wakeup_before_first_report);
    RUN(test_wakeup_24g_mode_is_4);
    RUN(test_wireless_start_bt);
    RUN(test_wireless_start_24g_keeps_bt_slot);
    RUN(test_wireless_start_out_of_range_is_bt1);
    RUN(test_wireless_pair);
    RUN(test_wireless_stop);
    RUN(test_battery_level_frame);
    RUN(test_rx_connection_state);
    RUN(test_rx_host_leds);
    RUN(test_rx_resyncs_after_noise);
    RUN(test_rx_24g_and_host_suspend);
    RUN(test_module_update_relay);
    RUN(test_module_update_only_on_usb);
    return check_summary("smart_ble");
}
