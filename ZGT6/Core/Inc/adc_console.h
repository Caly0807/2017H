#ifndef ADC_CONSOLE_H
#define ADC_CONSOLE_H

#include "main.h"

void ADC_Console_Init(SPI_HandleTypeDef *spi, UART_HandleTypeDef *uart);
void ADC_Console_Process(void);
void ADC_Console_DataReady(void);

#endif
