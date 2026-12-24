/* Host tests for keyboards/yunzii/al65/module.c, the port's UART protocol
 * with the wireless module. The expected bytes are the ones the vendor
 * firmware sends (test_smart_ble.c checks those against smart_ble.c); what
 * differs is the timing: the port queues frames and sends them from
 * module_task() at the module's pace instead of waiting in place. */
#include <stdint.h>
#include <string.h>

#include "check.h"
#include "fakes.h"
#include "module.h"

static int  changes;
static bool last_change;
void        module_connection_changed(bool now) {
    changes++;
    last_change = now;
}

/* Run module_task() for ms milliseconds of fake time, 1 ms at a time. */
static void run(uint32_t ms) {
    for (uint32_t i = 0; i < ms; i++) {
        module_task();
        fake_time_ms++;
    }
    module_task();
}

static void module_says(const uint8_t *bytes, size_t len) {
    fake_uart_rx_push(bytes, len);
    module_task();
}
#define MODULE_SAYS(...) module_says((const uint8_t[]){__VA_ARGS__}, sizeof((const uint8_t[]){__VA_ARGS__}))
#define TX_IS(...) CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, ((const uint8_t[]){__VA_ARGS__}), sizeof((const uint8_t[]){__VA_ARGS__}))

static const uint8_t start_bt2[22] = {0x55, 20, 0x00, 2, 'Y', 'U', 'N', 'Z', 'I', 'I', ' ', 'A', 'L', '6', '5', ' ', 'B', 'T', '2', 0, 0, 0};

/* started on mode m, connected, UART log cleared */
static void connected_on(uint8_t m) {
    module_start(m);
    run(400);
    MODULE_SAYS(0x55, 0x03, 0x00, m, 0x00);
    fake_uart_reset();
    run(20);
    changes = 0;
}

static size_t count_zeros(size_t from) {
    size_t n = 0;
    while (from + n < fake_uart_tx_len && fake_uart_tx[from + n] == 0) n++;
    return n;
}

static void test_start_wakes_waits_and_sends_twice(void) {
    fake_uart_reset();
    module_start(MODULE_BT2);
    CHECK_EQ(count_zeros(0), 60);
    CHECK_EQ(fake_uart_tx_len, 60); // nothing else before the module is on
    run(349);
    CHECK_EQ(fake_uart_tx_len, 60);
    run(1);
    CHECK_EQ(fake_uart_tx_len, 60 + 22);
    CHECK_BYTES(fake_uart_tx + 60, 22, start_bt2, 22);
    run(10);
    CHECK_EQ(fake_uart_tx_len, 60 + 44);
    CHECK_BYTES(fake_uart_tx + 82, 22, start_bt2, 22);
}

static void test_start_24g_and_out_of_range(void) {
    fake_uart_reset();
    module_start(MODULE_24G);
    run(400);
    CHECK_EQ(fake_uart_tx[60 + 3], 4);
    CHECK_EQ(fake_uart_tx[60 + 18], '4');
    fake_uart_reset();
    module_start(9);
    run(400);
    CHECK_EQ(fake_uart_tx[60 + 3], 1);
}

static void test_pair(void) {
    fake_uart_reset();
    module_pair(MODULE_BT3);
    run(400);
    CHECK_EQ(count_zeros(0), 60);
    const uint8_t pair[] = {0x55, 0x03, 0x00, 0x03, 0x01, 0x55, 0x03, 0x00, 0x03, 0x01};
    CHECK_BYTES(fake_uart_tx + 60, fake_uart_tx_len - 60, pair, sizeof(pair));
}

static void test_stop(void) {
    fake_uart_reset();
    module_stop();
    run(119);
    CHECK_EQ(fake_uart_tx_len, 60);
    run(1);
    const uint8_t stop[] = {0x55, 0x02, 0x00, 0x00};
    CHECK_BYTES(fake_uart_tx + 60, fake_uart_tx_len - 60, stop, sizeof(stop));
}

static void test_nothing_sent_while_disconnected(void) {
    module_start(MODULE_BT1);
    run(400);
    fake_uart_reset();
    report_keyboard_t kb = {.keys = {0x04}};
    module_send_keyboard(&kb);
    report_nkro_t nk = {.report_id = 6};
    module_send_nkro(&nk);
    module_send_extra(3, 0xE9);
    run(50);
    CHECK_EQ(fake_uart_tx_len, 0);
}

static void test_connection_state_for_the_current_mode_only(void) {
    module_start(MODULE_BT1);
    run(400);
    changes = 0;
    MODULE_SAYS(0x55, 0x03, 0x00, 0x02, 0x00); // BT2 connected: not ours
    CHECK(!module_is_connected());
    MODULE_SAYS(0x55, 0x03, 0x00, 0x01, 0x00);
    CHECK(module_is_connected());
    CHECK_EQ(changes, 1);
    CHECK(last_change);
    MODULE_SAYS(0x55, 0x03, 0x00, 0x01, 0x01);
    CHECK(!module_is_connected());
    CHECK_EQ(changes, 2);
}

static void test_host_leds_and_24g_suspend(void) {
    connected_on(MODULE_24G);
    MODULE_SAYS(0x55, 0x03, 0x01, 0x04, 0x02);
    CHECK_EQ(module_host_leds(), 0x02);
    MODULE_SAYS(0x55, 0x03, 0x01, 0x01, 0x00); // BT1 LEDs: not ours
    CHECK_EQ(module_host_leds(), 0x02);
    MODULE_SAYS(0x55, 0x03, 0x02, 0x04, 0xAA);
    CHECK(module_host_suspended());
    MODULE_SAYS(0x55, 0x03, 0x02, 0x04, 0xBB);
    CHECK(!module_host_suspended());
}

static void test_rx_resyncs_after_noise(void) {
    module_start(MODULE_BT1);
    run(400);
    MODULE_SAYS(0x13, 0x55, 0x55, 0x55, 0x03, 0x00, 0x01, 0x00);
    CHECK(module_is_connected());
    MODULE_SAYS(0x55, 0x7F, 0x55, 0x03, 0x00, 0x01, 0x01); // bad length, then a frame
    CHECK(!module_is_connected());
}

static void test_keyboard_frame(void) {
    connected_on(MODULE_BT1);
    report_keyboard_t kb = {.mods = 0x02, .keys = {0x04, 0x05}};
    module_send_keyboard(&kb);
    TX_IS(0x55, 0x09, 0x01, 0x02, 0x00, 0x04, 0x05, 0, 0, 0, 0);
}

static void test_nkro_frame_and_high_keys(void) {
    connected_on(MODULE_24G);
    report_nkro_t nk = {.report_id = 6, .mods = 0x01};
    nk.bits[0x04 / 8] |= 1 << (0x04 % 8);
    nk.bits[0x90 / 8] |= 1 << (0x90 % 8); // KC_LNG1
    module_send_nkro(&nk);
    run(10);
    uint8_t exp[2 + 0x12 + 11] = {0x55, 0x12, 0x06, 0x01, 0x10};
    const uint8_t kb[] = {0x55, 0x09, 0x01, 0x00, 0x00, 0x90, 0, 0, 0, 0, 0};
    memcpy(exp + 2 + 0x12, kb, sizeof(kb));
    CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, exp, sizeof(exp));
    /* the same high keys again: no second 6KRO frame */
    fake_uart_reset();
    module_send_nkro(&nk);
    run(10);
    CHECK_EQ(fake_uart_tx_len, 2 + 0x12);
}

/* Issue #20: after the link comes back, the first press of a high key must
 * be sent again even if it was the last one sent before. */
static void test_high_keys_forgotten_on_reconnect(void) {
    connected_on(MODULE_24G);
    report_nkro_t nk = {.report_id = 6};
    nk.bits[0x90 / 8] |= 1 << (0x90 % 8);
    module_send_nkro(&nk);
    run(10);
    MODULE_SAYS(0x55, 0x03, 0x00, 0x04, 0x01); // lost
    MODULE_SAYS(0x55, 0x03, 0x00, 0x04, 0x00); // back
    fake_uart_reset();
    module_send_nkro(&nk);
    run(10);
    CHECK_EQ(fake_uart_tx_len, 2 + 0x12 + 11);
}

static void test_extra_and_mouse_frames(void) {
    connected_on(MODULE_24G);
    module_send_extra(3, 0x00E9);
    run(5);
    TX_IS(0x55, 0x03, 0x03, 0xE9, 0x00);
    fake_uart_reset();
    report_mouse_t m = {.buttons = 1};
    module_send_mouse(&m);
    run(5);
    TX_IS(0x55, 0x06, 0x02, 0x01, 0, 0, 0, 0);
}

/* The vendor firmware never sent mouse movement from rest (its known bug,
 * test_smart_ble.c); the port does. */
static void test_mouse_movement_sent(void) {
    connected_on(MODULE_24G);
    report_mouse_t m = {.x = 5};
    module_send_mouse(&m);
    run(5);
    TX_IS(0x55, 0x06, 0x02, 0x00, 0x05, 0, 0, 0);
    fake_uart_reset();
    report_mouse_t rest = {0};
    module_send_mouse(&rest); // nothing changed, not moving
    run(5);
    CHECK_EQ(fake_uart_tx_len, 0);
}

static void test_battery_frame(void) {
    connected_on(MODULE_BT1);
    module_send_battery(57);
    TX_IS(0x55, 0x02, 0x09, 57);
}

/* Issue #6: reports are spaced by the module's pace without stopping the
 * caller: 8 ms on Bluetooth, 2 ms on 2.4 GHz. */
static void test_reports_paced(void) {
    connected_on(MODULE_BT1);
    report_keyboard_t a = {.keys = {0x04}}, none = {0};
    uint32_t          t = fake_time_ms;
    module_send_keyboard(&a);
    module_send_keyboard(&none);
    CHECK_EQ(fake_time_ms, t); // did not wait
    CHECK_EQ(fake_uart_tx_len, 11);
    run(7);
    CHECK_EQ(fake_uart_tx_len, 11);
    run(1);
    CHECK_EQ(fake_uart_tx_len, 22);

    connected_on(MODULE_24G);
    module_send_keyboard(&a);
    module_send_keyboard(&none);
    run(1);
    CHECK_EQ(fake_uart_tx_len, 11);
    run(1);
    CHECK_EQ(fake_uart_tx_len, 22);
}

/* Issue #20: reports queued for a link that went away are not sent. */
static void test_queued_reports_dropped_on_disconnect(void) {
    connected_on(MODULE_BT1);
    report_keyboard_t a = {.keys = {0x04}};
    for (int i = 0; i < 5; i++) module_send_keyboard(&a);
    CHECK_EQ(fake_uart_tx_len, 11);
    MODULE_SAYS(0x55, 0x03, 0x00, 0x01, 0x01);
    run(100);
    CHECK_EQ(fake_uart_tx_len, 11);
}

/* Issue #47: a new command replaces those not sent yet. */
static void test_new_command_replaces_the_queued_one(void) {
    /* pair, and 100 ms later stop: wake-up bytes twice, the stop command */
    fake_uart_reset();
    module_pair(MODULE_BT1);
    run(100);
    module_stop();
    run(1000);
    const uint8_t stop[] = {0x55, 0x02, 0x00, 0x00};
    CHECK_EQ(count_zeros(0), 120);
    CHECK_BYTES(fake_uart_tx + 120, fake_uart_tx_len - 120, stop, sizeof(stop));

    /* pair, and then start on another host: no pair command either */
    fake_uart_reset();
    module_pair(MODULE_BT1);
    run(100);
    module_start(MODULE_BT2);
    run(1000);
    CHECK_EQ(count_zeros(0), 120);
    CHECK_EQ(fake_uart_tx_len, 120 + 44);
    CHECK_BYTES(fake_uart_tx + 120, 22, start_bt2, 22);
}

/* Ten hosts asked for, 50 ms apart: the caller is never kept waiting (the
 * queue does not fill up), and only the last one is started, within the
 * pause running and its own. */
static void test_commands_in_a_row(void) {
    run(1000);
    fake_uart_reset();
    for (int i = 0; i < 10; i++) {
        uint32_t t = fake_time_ms;
        module_start(i % 2 ? MODULE_BT2 : MODULE_BT3);
        CHECK_EQ(fake_time_ms, t);
        run(50);
    }
    run(350 + 350 + 10);
    size_t wake = count_zeros(0);
    CHECK_EQ(fake_uart_tx_len, wake + 44);
    CHECK_BYTES(fake_uart_tx + wake, 22, start_bt2, 22);
    CHECK_BYTES(fake_uart_tx + wake + 22, 22, start_bt2, 22);
}

/* A full queue waits for room rather than dropping a report. */
static void test_full_queue_waits(void) {
    connected_on(MODULE_BT1);
    report_keyboard_t a = {.keys = {0x04}};
    for (int i = 0; i < 40; i++) module_send_keyboard(&a);
    run(400);
    CHECK_EQ(fake_uart_tx_len, 40 * 11);
}

static void test_keepalive(void) {
    connected_on(MODULE_BT1);
    module_keepalive();
    TX_IS(0, 0, 0, 0, 0);
}


/* ---- Module firmware update relay, the vendor's frames (issue #8) ---- */

static uint8_t relay_got[64];
static uint8_t relay_len;
static int     relay_count;
void           module_relay_from_module(const uint8_t *payload, uint8_t len) {
    memcpy(relay_got, payload, len);
    relay_len = len;
    relay_count++;
}

static void packet(uint8_t *p, uint8_t cmd) {
    for (int i = 0; i < 64; i++) p[i] = (uint8_t)(0x80 + i);
    p[0] = 0x0A;
    p[1] = cmd;
}

static void test_relay_to_module(void) {
    uint8_t p[64], frame[66];

    /* connect (0x55) and 0x00: wake-up bytes first */
    fake_uart_reset();
    packet(p, 0x55);
    CHECK(module_relay_to_module(p));
    CHECK_EQ(count_zeros(0), 60);
    frame[0] = 0x55;
    frame[1] = 0x40;
    memcpy(frame + 2, p, 64);
    CHECK_BYTES(fake_uart_tx + 60, fake_uart_tx_len - 60, frame, sizeof(frame));

    /* data (0x10): the frame only */
    fake_uart_reset();
    packet(p, 0x10);
    CHECK(module_relay_to_module(p));
    memcpy(frame + 2, p, 64);
    CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, frame, sizeof(frame));

    /* DFU start (0x02): the vendor copied 28 bytes and left the rest as
     * it was on the stack; the port sends zeros there */
    fake_uart_reset();
    packet(p, 0x02);
    CHECK(module_relay_to_module(p));
    memset(frame + 2, 0, 64);
    memcpy(frame + 2, p, 28);
    CHECK_BYTES(fake_uart_tx, fake_uart_tx_len, frame, sizeof(frame));

    /* anything up to 0x40 goes; above, it is VIA's EEPROM reset */
    packet(p, 0x40);
    CHECK(module_relay_to_module(p));
    packet(p, 0x41);
    CHECK(!module_relay_to_module(p));
    p[0] = 0x01; // another VIA command
    CHECK(!module_relay_to_module(p));
}

static void test_relay_waits_for_queued_frames(void) {
    connected_on(MODULE_BT1);
    report_keyboard_t a = {.keys = {0x04}};
    module_send_keyboard(&a);
    module_send_keyboard(&a);
    uint8_t p[64];
    packet(p, 0x10);
    module_relay_to_module(p);
    CHECK_EQ(fake_uart_tx_len, 11 + 11 + 66); // both reports first, in order
    CHECK_EQ(fake_uart_tx[22], 0x55);
    CHECK_EQ(fake_uart_tx[23], 0x40);
}

static void test_relay_from_module(void) {
    relay_count = 0;
    MODULE_SAYS(0x55, 0x05, 0x0A, 0x01, 0x02, 0x03, 0x04);
    CHECK_EQ(relay_count, 1);
    CHECK_EQ(relay_len, 5);
    CHECK_EQ(relay_got[0], 0x0A);
    CHECK_EQ(relay_got[4], 0x04);

    /* the packet for the tool, as the vendor made it */
    uint8_t out[64];
    module_relay_packet(relay_got, relay_len, out);
    uint8_t exp[64] = {0x0A, 0x01, 0x02, 0x03, 0x04};
    for (int i = 5; i < 64 - 5; i++) exp[i] = 0xFF; // last 5 left at 0
    CHECK_BYTES(out, 64, exp, 64);
}

/* After the first-level sleep: the next report is preceded by the wake-up
 * bytes and one start command (the vendor's smart_ble_wakeup()). */
static void test_wake_before_next_report(void) {
    connected_on(MODULE_BT2);
    module_wake_before_next_report();
    report_keyboard_t a = {.keys = {0x04}};
    module_send_keyboard(&a);
    run(20);
    CHECK_EQ(count_zeros(0), 60);
    CHECK_BYTES(fake_uart_tx + 60, 22, start_bt2, 22);
    CHECK_EQ(fake_uart_tx_len, 60 + 22 + 11);
    CHECK_EQ(fake_uart_tx[60 + 22], 0x55);
    /* only once */
    fake_uart_reset();
    module_send_keyboard(&a);
    run(20);
    CHECK_EQ(fake_uart_tx_len, 11);
}

/* module_flushed() sends what is due, and is true once all of it went out */
static void test_flush(void) {
    fake_uart_reset();
    module_stop();
    CHECK_EQ(fake_uart_tx_len, 60);
    CHECK(!module_flushed());
    run(119);
    CHECK(!module_flushed());
    CHECK_EQ(fake_uart_tx_len, 60);
    run(1);
    CHECK_EQ(fake_uart_tx_len, 64);
    CHECK(!module_flushed()); // and time for the UART to get it out
    run(10);
    CHECK(module_flushed());
}

int main(void) {
    RUN(test_start_wakes_waits_and_sends_twice);
    RUN(test_start_24g_and_out_of_range);
    RUN(test_pair);
    RUN(test_stop);
    RUN(test_nothing_sent_while_disconnected);
    RUN(test_connection_state_for_the_current_mode_only);
    RUN(test_host_leds_and_24g_suspend);
    RUN(test_rx_resyncs_after_noise);
    RUN(test_keyboard_frame);
    RUN(test_nkro_frame_and_high_keys);
    RUN(test_high_keys_forgotten_on_reconnect);
    RUN(test_extra_and_mouse_frames);
    RUN(test_mouse_movement_sent);
    RUN(test_battery_frame);
    RUN(test_reports_paced);
    RUN(test_queued_reports_dropped_on_disconnect);
    RUN(test_new_command_replaces_the_queued_one);
    RUN(test_commands_in_a_row);
    RUN(test_full_queue_waits);
    RUN(test_keepalive);
    RUN(test_relay_to_module);
    RUN(test_relay_waits_for_queued_frames);
    RUN(test_relay_from_module);
    RUN(test_wake_before_next_report);
    RUN(test_flush);
    return check_summary("module");
}
