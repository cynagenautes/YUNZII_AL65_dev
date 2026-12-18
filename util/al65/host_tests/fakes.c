/* Fakes for the hardware and QMK services the smart_kb16 vendor code calls. */
#include <string.h>

#include "quantum.h"

/* EECONFIG_KB_DATA_SIZE in keyboards/smart_kb16/mk650/config.h */
#define KB_DATA_SIZE 6

uint8_t fake_uart_tx[4096];
size_t  fake_uart_tx_len;

static uint8_t rx_buf[256];
static size_t  rx_head, rx_tail;

uint32_t fake_time_ms = 1000;

uint8_t fake_raw_hid[64];
uint8_t fake_raw_hid_len;
int     fake_raw_hid_count;

void *fake_host_driver;
int   fake_clear_keyboard_count;

uint8_t fake_kb_datablock[16];
int     fake_kb_datablock_writes;

bool     fake_plug_in;
bool     fake_pin_b1;
uint16_t fake_adc_value;
uint16_t fake_adc_vref = 1;

void fake_uart_reset(void) {
    fake_uart_tx_len = 0;
    rx_head = rx_tail = 0;
}

void fake_uart_rx_push(const uint8_t *data, size_t len) {
    for (size_t i = 0; i < len; i++) rx_buf[(rx_tail++) % sizeof(rx_buf)] = data[i];
}

size_t fake_uart_rx_pending(void) {
    return rx_tail - rx_head;
}

/* drivers/uart.h */
void uart_init(uint32_t baud) {
    (void)baud;
}
void uart_write(uint8_t data) {
    if (fake_uart_tx_len < sizeof(fake_uart_tx)) fake_uart_tx[fake_uart_tx_len++] = data;
}
void uart_transmit(const uint8_t *data, uint16_t length) {
    for (uint16_t i = 0; i < length; i++) uart_write(data[i]);
}
bool uart_available(void) {
    return rx_head != rx_tail;
}
uint8_t uart_read(void) {
    return uart_available() ? rx_buf[(rx_head++) % sizeof(rx_buf)] : 0;
}
void uart_receive(uint8_t *data, uint16_t length) {
    for (uint16_t i = 0; i < length; i++) data[i] = uart_read();
}

/* timer / wait */
uint32_t timer_read32(void) {
    return fake_time_ms;
}
uint32_t timer_elapsed32(uint32_t last) {
    return fake_time_ms - last;
}
void wait_ms(uint32_t ms) {
    fake_time_ms += ms;
}

/* host */
static host_driver_t *driver;
void host_set_driver(host_driver_t *d) {
    driver           = d;
    fake_host_driver = d;
}
host_driver_t *host_get_driver(void) {
    return driver;
}
uint8_t host_keyboard_leds(void) {
    return 0;
}
void clear_keyboard(void) {
    fake_clear_keyboard_count++;
}

/* Copied verbatim from tmk_core/protocol/report.c (MOUSE_EXTENDED_REPORT off):
 * the real one the firmware links. */
bool has_mouse_report_changed(report_mouse_t *new_report, report_mouse_t *old_report) {
    // memcmp doesn't work here because of the `report_id` field when using
    // shared mouse endpoint
    bool changed = ((new_report->buttons != old_report->buttons) ||
                    (new_report->x != 0 && new_report->x != old_report->x) || (new_report->y != 0 && new_report->y != old_report->y) || (new_report->h != 0 && new_report->h != old_report->h) || (new_report->v != 0 && new_report->v != old_report->v));
    return changed;
}

/* eeconfig kb datablock (EECONFIG_KB_DATA_SIZE bytes) */
void eeconfig_read_kb_datablock(void *data) {
    memcpy(data, fake_kb_datablock, KB_DATA_SIZE);
}
void eeconfig_update_kb_datablock(const void *data) {
    memcpy(fake_kb_datablock, data, KB_DATA_SIZE);
    fake_kb_datablock_writes++;
}

void raw_hid_send(uint8_t *data, uint8_t length) {
    memcpy(fake_raw_hid, data, length > sizeof(fake_raw_hid) ? sizeof(fake_raw_hid) : length);
    fake_raw_hid_len = length;
    fake_raw_hid_count++;
}

/* GPIO / ADC (battery.c) */
bool fake_read_pin(pin_t pin) {
    return pin == B1 ? fake_pin_b1 : false;
}
bool get_plug_mode(void) {
    return fake_plug_in;
}
uint16_t get_adc_value(void) {
    return fake_adc_value;
}
uint16_t get_adc_vref(void) {
    return fake_adc_vref;
}
