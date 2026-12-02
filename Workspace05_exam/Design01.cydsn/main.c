#include "project.h"

int main(void)
{
    uint8 paused = 0;
    uint8 previous = 1;
    uint8 current;

    CyGlobalIntEnable;

    WaveDAC8_1_Start();
    WaveDAC8_2_Start();

    WaveDAC8_1_SetSpeed(WaveDAC8_1_HIGHSPEED);
    WaveDAC8_2_SetSpeed(WaveDAC8_2_HIGHSPEED);

    Clock_Message_Start();
    Clock_Carrier_Start();

    for (;;)
    {
        current = Pin_SW_Read();

        if (current != previous)
        {
            CyDelay(20);

            if (Pin_SW_Read() == current)
            {
                if (previous == 1 && current == 0)
                {
                    paused = !paused;

                    if (paused)
                    {
                        Clock_Message_StopBlock();
                        Clock_Carrier_StopBlock();
                    }
                    else
                    {
                        Clock_Message_Start();
                        Clock_Carrier_Start();
                    }
                }

                previous = current;
            }
        }

        CyDelay(1);
    }
}