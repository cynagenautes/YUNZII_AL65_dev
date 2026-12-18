// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#include "quantum.h"

/* Pins outside the matrix (from the vendor firmware, keyboards/smart_kb16) */
#define AL65_USB_PULLUP_PIN A8 // high: D+ pull-up on, the PC sees the keyboard
#define AL65_LED_POWER_PIN A7  // high: power to the 153 LEDs

/* Written to EECONFIG_KEYBOARD when the settings are initialised: "AL65". */
#define AL65_EECONFIG_MARK 0x414C3635UL

void keyboard_pre_init_kb(void) {
    /* The board file sets DR10 to RTC_BOOTLOADER_FLAG on every boot, so that
     * any reset enters the bootloader. The vendor firmware never did, and
     * its bootloader is a modified one: keep the vendor behaviour. */
    BKP->DR10 = 0;

    gpio_set_pin_output(AL65_USB_PULLUP_PIN);
    gpio_write_pin_high(AL65_USB_PULLUP_PIN);
    gpio_write_pin_low(AL65_LED_POWER_PIN);
    gpio_set_pin_output(AL65_LED_POWER_PIN);

    /* Settings saved by the vendor firmware (or any other) are laid out
     * differently: start from the defaults instead of reading them. */
    if (eeconfig_is_enabled() && eeconfig_read_kb() != AL65_EECONFIG_MARK) {
        eeconfig_disable();
    }

    keyboard_pre_init_user();
}

void keyboard_post_init_kb(void) {
    /* Columns use PA14 (SWCLK), PA15 and PB3: release both SWD and JTAG
     * (the board file only releases JTAG). No debugger can attach after
     * this, as with the vendor firmware.
     *
     * Written the way the vendor firmware does it, the only way seen to
     * work on the keyboard: back to the reset value first, then SWD and
     * JTAG off, here after the matrix is set up. A single write of
     * SWJ_CFG_DISABLE in keyboard_pre_init_kb() left PA14 to SWD (stage 0
     * test: the keys of column 8 were dead), why is not known. */
    AFIO->MAPR = (AFIO->MAPR & ~AFIO_MAPR_SWJ_CFG_Msk);
    AFIO->MAPR |= AFIO_MAPR_SWJ_CFG_DISABLE;

    keyboard_post_init_user();
}

void eeconfig_init_kb(void) {
    eeconfig_update_kb(AL65_EECONFIG_MARK);
    eeconfig_init_user();
}

/* Entering the bootloader and resetting, as the vendor firmware does
 * (its changes to platforms/chibios/bootloaders/stm32duino.c). */
void bootloader_jump(void) {
    BKP->DR10 = RTC_BOOTLOADER_JUST_UPLOADED;
    NVIC_SystemReset();
}

void mcu_reset(void) {
    NVIC_SystemReset();
}
