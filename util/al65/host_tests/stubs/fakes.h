/* Host-side fakes for the YUNZII AL65 vendor code (keyboards/smart_kb16).
 *
 * The vendor sources are compiled unchanged against these stubs, so the
 * tests see the same bytes the firmware would put on the UART to the
 * wireless module, read the same bytes back, and so on.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* UART to the wireless module: everything written is logged in order. */
extern uint8_t  fake_uart_tx[4096];
extern size_t   fake_uart_tx_len;
void            fake_uart_reset(void);
/* Bytes the module "sends": queued, then read one by one by the firmware. */
void            fake_uart_rx_push(const uint8_t *data, size_t len);
size_t          fake_uart_rx_pending(void);

/* Time: wait_ms() advances the fake clock. */
extern uint32_t fake_time_ms;

/* raw_hid_send(): last packet sent to the host. */
extern uint8_t  fake_raw_hid[64];
extern uint8_t  fake_raw_hid_len;
extern int      fake_raw_hid_count;

/* Host driver currently registered with host_set_driver(). */
struct host_driver_t_tag;
extern void    *fake_host_driver;
extern int      fake_clear_keyboard_count;

/* EEPROM kb datablock: what eeconfig_{read,update}_kb_datablock() see. */
extern uint8_t  fake_kb_datablock[16];
extern int      fake_kb_datablock_writes;

/* GPIO / ADC for battery.c */
extern bool     fake_plug_in;
extern bool     fake_pin_b1;
extern uint16_t fake_adc_value;
extern uint16_t fake_adc_vref;
