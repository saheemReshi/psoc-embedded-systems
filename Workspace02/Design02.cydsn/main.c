
#include "project.h"

int main(void)
{
    char command[20];
    int index = 0;
    CyGlobalIntEnable; /* Enable global interrupts. */
    
    UART_1_Start();

    /* Place your initialization/startup code here (e.g. MyInst_Start()) */



for(;;)
{
if(UART_1_GetRxBufferSize() > 0)
{
    command[index] = UART_1_GetChar();

    if(command[index] == '\0')
    {
        //command[index] = '\0';

        if(strcmp(command, "LED ON") == 0)
        {
            LED_1_Write(1);
        }
        else if(strcmp(command, "LED OFF") == 0)
        {
            LED_1_Write(0);
        }

        index = 0;
    }
    else
    {
        index++;
    }
}
}
}
