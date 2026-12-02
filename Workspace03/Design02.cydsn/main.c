
#include "project.h"

CY_ISR (static_variable_isr)
{
    static int count = 0;
    
    count++;
    
    if(count == 3)
    {
        LED_1_Write(1);
        count = 0;
    }
    else
    {
        LED_1_Write(0);
    }
    
    
    S_1_ClearInterrupt();
}




int main(void)
{
    CyGlobalIntEnable; /* Enable global interrupts. */

    
    isr_1_StartEx(static_variable_isr);
    
    
    /* Place your initialization/startup code here (e.g. MyInst_Start()) */ 
    
    
    for(;;)
    {       
        /* Place your application code here. */
    }
}

