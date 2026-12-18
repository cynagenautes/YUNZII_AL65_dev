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
