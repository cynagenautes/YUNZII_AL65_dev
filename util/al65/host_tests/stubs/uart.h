/* QMK uart.h signatures (drivers/uart.h), backed by the fakes in fakes.c */
#pragma once
#include <stdbool.h>
#include <stdint.h>
void    uart_init(uint32_t baud);
void    uart_write(uint8_t data);
uint8_t uart_read(void);
void    uart_transmit(const uint8_t *data, uint16_t length);
void    uart_receive(uint8_t *data, uint16_t length);
bool    uart_available(void);
