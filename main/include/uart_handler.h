#pragma once

#include <stddef.h>
#include <stdint.h>

void uart_init(void);
void uart_read_task(void *arg);
void uart_send_bytes(const uint8_t *data, size_t len);