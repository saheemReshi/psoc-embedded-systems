
#include <stdio.h>
#include "project.h"
#include "FreeRTOS.h"
#include "task.h"
#include "semphr.h"

extern void FreeRTOS_Start();

// 100 samples for one sine-wave cycle
// Output: 0-2 V, with 1 V peak amplitude
const uint8 sine_table[100] =
{
     63, 66, 70, 74, 78, 82, 86, 89, 93, 96,
     99,102,105,108,111,113,115,117,119,121,
    122,123,124,125,125,125,125,125,124,123,
    122,121,119,117,115,113,111,108,105,102,
     99, 96, 93, 89, 86, 82, 78, 74, 70, 66,
     63, 59, 55, 51, 47, 43, 39, 36, 32, 29,
     26, 23, 20, 17, 14, 12, 10,  8,  6,  4,
      3,  2,  1,  0,  0,  0,  0,  0,  1,  2,
      3,  4,  6,  8, 10, 12, 14, 17, 20, 23,
     26, 29, 32, 36, 39, 43, 47, 51, 55, 59
};

// 10 samples for one 10 Hz square-wave cycle
const uint8 square_table[10] =
{
    0, 0, 0, 0, 0,
    250, 250, 250, 250, 250
};

// Shared FreeRTOS objects
SemaphoreHandle_t buttonSemaphore;
TaskHandle_t counterHandle;

// Task 1: Sine wave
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

// Task 2: Square wave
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

// Task 3: LED toggle
void led_task(void *params)
{
    TickType_t lastWake = xTaskGetTickCount();

    for(;;)
    {
        led_Write(!led_Read());

        vTaskDelayUntil(&lastWake, pdMS_TO_TICKS(500));
    }
}

// Task 4: UART counter
void counter_task(void *params)
{
    uint32 count = 1;
    char msg[24];

    for(;;)
    {
        sprintf(msg, "%lu\r\n", (unsigned long)count);
        UART_PutString(msg);
        count++;

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}

// Task 5: Button control
void control_task(void *params)
{
    uint8 running = 0;

    for(;;)
    {
        xSemaphoreTake(buttonSemaphore, portMAX_DELAY);

        if(running == 0)
        {
            vTaskResume(counterHandle);
            running = 1;
        }
        else
        {
            vTaskSuspend(counterHandle);
            running = 0;
        }
    }
}

// Push-button interrupt handler
CY_ISR(button_isr)
{
    BaseType_t higherPriorityTaskWoken = pdFALSE;

    xSemaphoreGiveFromISR(
        buttonSemaphore,
        &higherPriorityTaskWoken
    );

    portYIELD_FROM_ISR(higherPriorityTaskWoken);
}

int main(void)
{
    CyGlobalIntEnable;

    // Hardware initialization
    VDAC8_1_Start();
    VDAC8_2_Start();
    UART_Start();
    UART_ClearTxBuffer();

    // Configure FreeRTOS interrupt vectors
    FreeRTOS_Start();

    // Create binary semaphore
    buttonSemaphore = xSemaphoreCreateBinary();

    if(buttonSemaphore == NULL)
    {
        for(;;) {}
    }

    // Create Tasks 1, 2, and 3
    xTaskCreate(sine_task, "Sine", 256, NULL, 4, NULL);
    xTaskCreate(square_task, "Square", 256, NULL, 4, NULL);
    xTaskCreate(led_task, "LED", 200, NULL, 3, NULL);

    // Create Task 4 and save its handle
    if(xTaskCreate(counter_task, "Counter", 256,
                   NULL, 2, &counterHandle) != pdPASS)
    {
        for(;;) {}
    }

    // Initially keep Task 4 suspended
    vTaskSuspend(counterHandle);

    // Create Task 5: highest priority
    xTaskCreate(control_task, "Control", 256,
                NULL, 5, NULL);

    isr_1_StartEx(button_isr);

    // Start the FreeRTOS scheduler
    vTaskStartScheduler();

    for(;;) {}
}
