
#include "project.h"

CY_ISR(uart_isr)
{
    char command;
    
    if(UART_1_GetRxBufferSize() > 0)
    {
        command = UART_1_GetChar();//don't need to do the clear interrupt, as it clears the interrupt by default(see datasheet)
        
        if(command == '1')
        {
            LED_1_Write(1);
        }
        else if(command == '0')
        {
            LED_1_Write(0);
        }

    }
    
}



int main(void)
{
    CyGlobalIntEnable; /* Enable global interrupts. */

    UART_1_Start();
    
    isr_1_StartEx(uart_isr);
    
    /* Place your initialization/startup code here (e.g. MyInst_Start()) */

    for(;;)
    {
        /* Place your application code here. */
    }
}
