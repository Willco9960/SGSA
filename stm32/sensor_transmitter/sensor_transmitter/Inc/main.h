
#ifndef MAIN_H
#define MAIN_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>
#include "stm32l4xx.h"
#include "stm32l4xx_hal.h"

extern UART_HandleTypeDef huart1;

void Error_Handler(void);

#ifdef __cplusplus
}
#endif

#endif
