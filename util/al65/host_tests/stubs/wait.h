/* Host stand-in for QMK's wait.h: wait_ms() moves the fake clock. */
#pragma once
#include <stdint.h>
void wait_ms(uint32_t ms);
