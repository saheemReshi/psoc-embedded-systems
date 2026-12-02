#include <project.h>

int main(void)
{
    CyGlobalIntEnable; /* Enable global interrupts. */

    Pin_1_SetDriveMode(Pin_1_DM_STRONG);// whatever is in main.c will have highest priority! More than
    for(;;)
    {
        /* Turn LED ON */
        Pin_1_Write(1);
        CyDelay(500);
        Pin_1_Write(0);
        CyDelay(500);
    }
}