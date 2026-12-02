#include "project.h"


// Bot RISING AND FALLING
/* THIS PIN 2[2] HAS A SWITCH CONNECTED TO GROUND - WILL SEE IN THE DATASHEET! 
so kept on resistive pull up, so when switch pressed, then connected to ground
*/
CY_ISR (switch_isr_led)
{
    /*
    if(S_1_Read() == 0)
    {
        LED_1_Write(1);
    }
    else
    {
        LED_1_Write(0);
    }
    */
    LED_1_Write(!LED_1_Read());
    
    S_1_ClearInterrupt();

}



int main(void)
{
    

    CyGlobalIntEnable; /* Enable global interrupts. */
    
    
    
   isr_1_StartEx(switch_isr_led);

    /* Place your initialization/startup code here (e.g. MyInst_Start()) */

    for(;;)
    {
        /* Place your application code here. */
    }
}
