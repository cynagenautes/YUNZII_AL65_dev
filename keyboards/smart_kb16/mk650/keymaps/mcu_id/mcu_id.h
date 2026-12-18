// Copyright 2026
// SPDX-License-Identifier: GPL-2.0-or-later
//
// Prints registers and memory-map probes that tell a genuine STM32F103 from
// its clones (GD32, APM32, CKS32, ...) on the QMK console. Read-only.
#pragma once

#include <stdint.h>

/* Called from housekeeping with the current time in ms; prints at most one
 * line per call (the console drops whatever does not fit in 31 bytes). */
void mcu_id_task(uint32_t now_ms);
