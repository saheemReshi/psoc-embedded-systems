#include <project.h>

int main() {
    CyGlobalIntEnable;

    // Set LED_1 pin to Strong Drive
    LED_1_SetDriveMode(LED_1_DM_STRONG);

    S_1_SetDriveMode(S_1_DM_RES_UP);
    S_1_Write(1);

    while (1) {

        if (S_1_Read() == 0)
        {
            LED_1_Write(1);
        }
        else
        {
            LED_1_Write(0);
        }

    }

}