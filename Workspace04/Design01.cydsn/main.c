
#include "project.h"

int main(void)
{
    CyGlobalIntEnable; /* Enable global interrupts. */
    PWM_1_Start();
    int bright = 0;
    int direction = 0;

    /* Place your initialization/startup code here (e.g. MyInst_Start()) */

while(1)
{
    PWM_1_WriteCompare(bright);/*here we are changing the duty cycle of the pwm, which changes the intensity, 
    ie changing the compare value*/
    /* changing the period of the pwm will change the intensity and all*/
    bright = bright + (direction * 10);
    CyDelay(1000);
    
    if(bright == 100)
    {
        bright = 100;
        direction = -1;
    }
    
    else if(bright == 0)
    {
        bright = 0;
        direction = 1;
    }
    
}
}