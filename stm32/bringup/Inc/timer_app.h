#ifndef TIMER_APP_H
#define TIMER_APP_H

#include "stm32f4xx_hal.h"

void timer_app_init(TIM_HandleTypeDef *encoder, TIM_HandleTypeDef *rgb,
                    UART_HandleTypeDef *bridge, UART_HandleTypeDef *usb);
void timer_app_poll(void);

#endif
