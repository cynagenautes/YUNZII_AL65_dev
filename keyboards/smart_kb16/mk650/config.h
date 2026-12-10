/* Copyright 2022 Jacky
 *
 * This program is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program.  If not, see <http://www.gnu.org/licenses/>.
 */

#pragma once 

#define DYNAMIC_KEYMAP_LAYER_COUNT 8

/* UART Config  */
#define SERIAL_DRIVER SD1
#define SD1_TX_PAL_MODE PAL_MODE_ALTERNATE_PUSHPULL

#define WEAR_LEVELING_LOGICAL_SIZE 4096
#define WEAR_LEVELING_BACKING_SIZE (WEAR_LEVELING_LOGICAL_SIZE * 2)

/*module updata*/
#define Module_Updata 

#define DEBOUNCE 6

/*RGB_MATRIX由PWM驱动需要设置的一下变量*/
#define RGB_MATRIX_LED_COUNT 153
#define WS2812_PWM_DRIVER PWMD4
#define WS2812_PWM_CHANNEL 3
#define WS2812_DMA_STREAM STM32_DMA1_STREAM7
#define WS2812_DMA_CHANNEL 7
/* ベンダーが drivers/ws2812.h と ws2812_pwm.c で書き換えていた既定値をキーボード側へ移設 */
#define WS2812_TIMING 1645
#define WS2812_T1H 870
#define WS2812_T0H 332
#define WS2812_PWM_TARGET_PERIOD 800000

#define RGB_MATRIX_FRAMEBUFFER_EFFECTS     
#define RGB_MATRIX_KEYPRESSES     
#define RGB_MATRIX_MAXIMUM_BRIGHTNESS 144
#define RGB_MATRIX_VAL_STEP 36   //rgb_matrix灯的亮度步进为36
#define RGB_MATRIX_SPD_STEP 64      //rgb_matrix灯的速度步进为64

/*RGBLIGHT的参数设置*/
#define RGBLIGHT_LIMIT_VAL 100
#define RGBLIGHT_DEFAULT_VAL  100
#define RGBLIGHT_VAL_STEP 25    //rgb_matrix灯的亮度步进为25
#define RGBLIGHT_DEFAULT_MODE   RGBLIGHT_MODE_RAINBOW_SWIRL+5
#define RGBLIGHT_DISABLE_KEYCODES

/*定义有哪些中断线*/
#define INTERRUPT_TRIGGER_0
#define INTERRUPT_TRIGGER_1
#define INTERRUPT_TRIGGER_2
#define INTERRUPT_TRIGGER_3
#define INTERRUPT_TRIGGER_4

#define EECONFIG_KB_DATA_SIZE  6