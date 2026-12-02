#include "project.h"

int main(void)
{
    CyGlobalIntEnable; /* Enable global interrupts. */
    
    UART_1_Start();//just starting the uart block which we pasted on the schematic

    /* Place your initialization/startup code here (e.g. MyInst_Start()) */

    for(;;)
    {
        UART_1_PutString("Hello World \n\r");
       
        
        CyDelay(500);
        /* Place your application code here. */
    }
}