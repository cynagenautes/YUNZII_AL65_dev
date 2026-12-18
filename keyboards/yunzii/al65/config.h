// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

/* Settings storage (wear leveling on the MCU flash), the same as the vendor
 * firmware (keyboards/smart_kb16): the last 8 KB of the flash as ChibiOS
 * sees it, which board.h makes a 512 KB part with 2 KB pages. That is
 * 0x0807E000-0x0807FFFF, outside the 128 KB the chip reports, and works on
 * the keyboard (see issue #19). */
#define WEAR_LEVELING_LOGICAL_SIZE 4096
#define WEAR_LEVELING_BACKING_SIZE (WEAR_LEVELING_LOGICAL_SIZE * 2)

/* LEDs: one WS2812 chain on B8, driven by TIM4 channel 3 PWM with DMA1
 * channel 7 (TIM4_UP): the 68 key LEDs (RGB Matrix), then the 85 under the
 * case (rgblight). lighting.c puts the two into one frame. */
#define WS2812_LED_COUNT 153
#define WS2812_PWM_DRIVER PWMD4
#define WS2812_PWM_CHANNEL 3
#define WS2812_PWM_DMA_STREAM STM32_DMA1_STREAM7
#define WS2812_PWM_DMA_CHANNEL 7
/* The bit timing of the vendor firmware: 1.25 us per bit, a 0 high for
 * 250 ns, a 1 high for 850 ns (its edits to ws2812_pwm.c, 350 / 800 ns
 * upstream then). */
#define WS2812_TIMING 1250
#define WS2812_T0H 250
#define WS2812_T1H 850

/* As the vendor firmware: rainbow swirl, its sixth speed */
#define RGBLIGHT_DEFAULT_MODE (RGBLIGHT_MODE_RAINBOW_SWIRL + 5)

/* For the reactive and the heatmap / digital rain effects */
#define RGB_MATRIX_KEYPRESSES
#define RGB_MATRIX_FRAMEBUFFER_EFFECTS

/* The keyboard's own saved settings (wireless.c). The version is "AL65"
 * and a layout number: settings of another version are reset at boot. */
#define EECONFIG_KB_DATA_SIZE 4
#define EECONFIG_KB_DATA_VERSION 0x414C3601UL

/* Raw HID (VIA) reports of 64 bytes, as the vendor firmware: its tool that
 * updates the wireless module's firmware through the keyboard sends 64-byte
 * packets (module.c, module_relay_*). VIA works with either size. */
#define RAW_EPSIZE 64

/* The battery is read every 10 s (battery_monitor.c), as the vendor firmware */
#define BATTERY_SAMPLE_INTERVAL 10000
