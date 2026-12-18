// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#define HAL_USE_PWM TRUE    // WS2812
#define HAL_USE_SERIAL TRUE // the wireless module, USART1
#define HAL_USE_ADC TRUE    // the battery (battery_monitor.c)
#define PAL_USE_CALLBACKS TRUE // a key edge ending STOP mode (sleep.c)

#include_next <halconf.h>
