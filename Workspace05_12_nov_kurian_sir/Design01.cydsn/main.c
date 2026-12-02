// main.c
#include <stdio.h>
#include "hal.h"

int main(void)
{
    char txBuf[50];

    HAL_Init();
    HAL_UART_Init();

    snprintf(txBuf, sizeof(txBuf), "Hello World!!!\r\n");
    HAL_UART_Write(txBuf);

    while (1)
    {
        /* Do nothing */
    }
}