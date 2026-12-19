// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include_next <mcuconf.h>

#undef STM32_PWM_USE_TIM4
#define STM32_PWM_USE_TIM4 TRUE // WS2812 on B8 (TIM4_CH3)

#undef STM32_SERIAL_USE_USART1
#define STM32_SERIAL_USE_USART1 TRUE // the wireless module (A9 TX, A10 RX)

#undef STM32_ADC_USE_ADC1
#define STM32_ADC_USE_ADC1 TRUE // the battery (B1 and the internal reference)
