// Copyright 2026 cynagenautes
// SPDX-License-Identifier: GPL-2.0-or-later

#pragma once

#include_next <board.h>

/* The MCU is a GD32F303CB-like part (Cortex-M4, 128 KB flash, 2 KB flash
 * pages, issue #14). Built as an STM32F103, ChibiOS would assume 1 KB
 * pages; the high-density F103xE has 2 KB pages, so the flash driver and
 * the settings storage erase what the chip erases. Kept from the vendor
 * firmware, which also places the storage from it (config.h). */
#undef STM32F103xB
#define STM32F103xE
