#include "project.h"
//needed to turn on tc in advanced in counter, 
/*when ever the counter counts upto the period value, it generates the interrupt */
/*when counter reaches 1000, tc turns to 1*/
/*got the toggling led, then later enabled hw connection in led and connected it to the tc */

CY_ISR(counter_isr)
{
    LED_1_Write(~LED_1_Read());
    
   Counter_1_ReadStatusRegister();//it clears the interrupt reg as well
}
    

int main(void)
{
    
    CyGlobalIntEnable; /* Enable global interrupts. */
    Counter_1_Start();
    
    isr_1_StartEx(counter_isr);//can remove it entirely when hw connection is enabled as it won't be called as tc is connected to the led now, the firmware will have preference
    
    /* Place your initialization/startup code here (e.g. MyInst_Start()) */

    for(;;)
    {
        /* Place your application code here. */
    }
}