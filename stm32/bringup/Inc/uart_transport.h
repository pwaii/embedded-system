#ifndef UART_TRANSPORT_H
#define UART_TRANSPORT_H

#include "link.h"
#include "stm32f4xx_hal.h"

typedef enum { UART_RX_EMPTY, UART_RX_BYTE, UART_RX_LOST } uart_rx_result_t;

void uart_transport_init(UART_HandleTypeDef *bridge, UART_HandleTypeDef *usb);
void uart_transport_service(void);
bool uart_transport_write(void *context, link_port_t port, const char *line, uint8_t length);
uart_rx_result_t uart_transport_read(char *byte);

#endif
