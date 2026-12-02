// hal.c 
#include "project.h" // MCU-Specific
#include "hal.h"
void HAL_Init(void)      { CyGlobalIntEnable; } // MCU-Specific
void HAL_UART_Init(void) { UART_Start(); } // MCU-Specific
void HAL_UART_Write(const char *str) { UART_PutString(str); } // MCU-Specific