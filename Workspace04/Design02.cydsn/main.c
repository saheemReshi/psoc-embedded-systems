#include "project.h"
// needed udb in the counter for the count thing for each switch press
// something called debouncing in a switch, when press it,
// the two ends don't immdiately get connected but connect and then disconnect multiple times before stablizing, hence debouncer used
// debouncer just outputs a smoots transition instead of the other oscillating thing, so we only get one high to low when switch is pressed
// choosing falling edge because it's connected to ground when switch is pressed
// also enable interrupt on tc on the counter, when counter is 1, tc will also be 1 and interrupt will be called(done in last class)
// edge detector gives 1 when it sees falling edge which triggers the counter
//keep the drivemode of switch as resistive pullup
CY_ISR(Count_Handler)
{
    LED_1_Write(~LED_1_Read());
    
    Press_counter_ReadStatusRegister();//it clears the interrupt reg as well
}
    
//need to turn on the led after pressing the switch ten times
int main(void)
{
    
    CyGlobalIntEnable; /* Enable global interrupts. */
    Press_counter_Start();
    
    Count_ISR_StartEx(Count_Handler);//can remove it entirely when hw connection is enabled as it won't be called as tc is connected to the led now, the firmware will have preference
    
    /* Place your initialization/startup code here (e.g. MyInst_Start()) */

    for(;;)
    {
        /* Place your application code here. */
    }
}