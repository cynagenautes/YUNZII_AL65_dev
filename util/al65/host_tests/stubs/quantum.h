/* Minimal stand-in for QMK's quantum.h: only what the smart_kb16 vendor
 * sources under test use. Report structs and the host driver come from the
 * real QMK headers (tmk_core/protocol/report.h, host_driver.h). */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "fakes.h"
#include "report.h"
#include "host.h"
#include "uart.h"

/* keycodes used by mk650.h's enum */
#define QK_KB_0 0x7E00
#define SAFE_RANGE 0x7E40

uint32_t timer_read32(void);
uint32_t timer_elapsed32(uint32_t last);
void     wait_ms(uint32_t ms);

void clear_keyboard(void);
bool has_mouse_report_changed(report_mouse_t *new_report, report_mouse_t *old_report);

void eeconfig_read_kb_datablock(void *data);
void eeconfig_update_kb_datablock(const void *data);

void raw_hid_send(uint8_t *data, uint8_t length);

/* GPIO */
typedef uint32_t pin_t;
#define B1 1
#define readPin(pin) fake_read_pin(pin)
bool fake_read_pin(pin_t pin);

/* adc.h refers to the STM32 ADC register block */
typedef struct ADC_TypeDef ADC_TypeDef;
