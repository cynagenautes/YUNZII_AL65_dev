#pragma once
#include <stdint.h>
#include "host_driver.h"
void           host_set_driver(host_driver_t *driver);
host_driver_t *host_get_driver(void);
uint8_t        host_keyboard_leds(void);
