
#include "project.h"
#include "FreeRTOS.h"
#include "task.h"

extern void FreeRTOS_Start();

// VDAC8 range: 0-4.08 V
// Each DAC count = 16 mV

// 100 samples: 1 Hz sine, 1 V amplitude
// 1 V DC offset -> output from 0 V to 2 V
const uint8 sine_table[100] =
{
     63,  66,  70,  74,  78,  82,  86,  89,  93,  96,
     99, 102, 105, 108, 111, 113, 115, 117, 119, 121,
    122, 123, 124, 125, 125, 125, 125, 125, 124, 123,
    122, 121, 119, 117, 115, 113, 111, 108, 105, 102,
     99,  96,  93,  89,  86,  82,  78,  74,  70,  66,
     63,  59,  55,  51,  47,  43,  39,  36,  32,  29,
     26,  23,  20,  17,  14,  12,  10,   8,   6,   4,
      3,   2,   1,   0,   0,   0,   0,   0,   1,   2,
      3,   4,   6,   8,  10,  12,  14,  17,  20,  23,
     26,  29,  32,  36,  39,  43,  47,  51,  55,  59
};

// 10 samples: 10 Hz square, 0 V to 2 V
const uint8 square_table[10] =
{
    0, 0, 0, 0, 0,
    250, 250, 250, 250, 250
};

// Task 1: Generate 1 Hz sine wave
void sine_task(void *params)
{
    uint8 i = 0;
    TickType_t lastWake = xTaskGetTickCount();

    for(;;)
    {
        VDAC8_1_SetValue(sine_table[i]);

        i = (i + 1) % 100;

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(10));
    }
}

// Task 2: Generate 10 Hz square wave
void square_task(void *params)
{
    uint8 i = 0;
    TickType_t lastWake = xTaskGetTickCount();

    for(;;)
    {
        VDAC8_2_SetValue(square_table[i]);

        i = (i + 1) % 10;

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(10));
    }
}

// Task 3: Toggle LED every 500 ms
void led_task(void *params)
{
    TickType_t lastWake = xTaskGetTickCount();

    for(;;)
    {
        led_Write(!led_Read());

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(500));
    }
}

int main(void)
{
    CyGlobalIntEnable;

    VDAC8_1_Start();
    VDAC8_2_Start();

    FreeRTOS_Start();

    xTaskCreate(sine_task, "Sine", 256, NULL, 5, NULL);
    xTaskCreate(square_task, "Square", 256, NULL, 5, NULL);
    xTaskCreate(led_task, "LED", 200, NULL, 5, NULL);

    vTaskStartScheduler();

    for(;;) {}
}
