/* Host stand-in for QMK's timer.h (fakes.c keeps the time). */
#pragma once
#include <stdint.h>
uint32_t timer_read32(void);
uint32_t timer_elapsed32(uint32_t last);
