/*
 * Student#1: Mohammed Ibrahim, IMT2023112, Mohammed.Ibrahim@iiitb.ac.in
 * Student#2: Saheem Showkat Reshi, IMT2023051, Showkat.Saheem@iiitb.ac.in
 * 
*/

#include "project.h"
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>



#define PWM_CLOCK_HZ       24000000UL
#define MIN_FREQUENCY      100000UL
#define MAX_FREQUENCY      1000000UL

#define MEASUREMENT_MS     1000UL
#define COUNTER_PERIOD     65535UL


/*
 * Set the PWM frequency while maintaining 50% duty cycle.
 *
 * PWM frequency:
 *
 *              PWM_CLOCK
 * f = ----------------------------
 *          Period + 1
 *
 * Therefore:
 *
 * Period = PWM_CLOCK / f - 1
 */
void SetPWMFrequency(uint32_t frequency)
{
    uint32_t period;
    uint32_t compare;

    uint32_t ticks;
/*
ticks = (PWM_CLOCK_HZ + frequency / 2) / frequency;//can leave this , no difference seen with this

period = ticks - 1;
*/
    period = (PWM_CLOCK_HZ ) / frequency -1;
    /*
     * 50% duty cycle.
     */
    compare = (period + 1) / 2;

    PWM_1_WritePeriod((uint8)period);
    PWM_1_WriteCompare((uint8)compare);
}


/*
 * Measure the PWM frequency using Counter_1.
 *
 * Counter_1 is a up counter.
 *
 * It starts at 65535 and decrements once for every
 * detected rising edge of the PWM.
 *
 * Number of PWM edges:
 *
 *      65535 - final_counter_value
 *
 * Measurement time = 10 ms


these are old comments, now using 24-bit counter
 */
uint32_t MeasureFrequency(void)
{
    uint32_t counter_value;

    Counter_1_Stop();

    Counter_1_WriteCounter(0);

    Counter_1_Start();

    CyDelay(1000);

    Counter_1_Stop();

    counter_value = Counter_1_ReadCounter();

    return counter_value;
}
/*
 * Read an integer frequency from UART.
 *
 * User enters something like:
 *
 *      500000
 *
 * followed by Enter.
 */
uint32_t ReadFrequency(void)
{
    char buffer[20];
    uint8 index = 0;
    char c;

    while (1)
    {
        /*
         * Wait until a character arrives.
         */
        while (UART_1_GetRxBufferSize() == 0)
        {
        }

        c = UART_1_GetChar();

        /*
         * Enter key.
         */
        if ((c == '\r') || (c == '\n'))
        {
            buffer[index] = '\0';

            UART_1_PutString("\r\n");

            break;
        }

        /*
         * Accept only digits.
         */
        if ((c >= '0') && (c <= '9'))
        {
            if (index < sizeof(buffer) - 1)
            {
                buffer[index++] = c;

                /*
                 * Echo character to terminal.
                 */
                UART_1_PutChar(c);
            }
        }
    }

    return (uint32_t)atoi(buffer);
}


int main(void)
{
    uint32_t requested_frequency;
    uint32_t measured_frequency;

    CyGlobalIntEnable;

    /*
     * Start UART.
     */
    UART_1_Start();
    
   
    /*
     * Start PWM.
     *
     * The initial configuration in Creator is:
     * Period = 239
     * Compare = 120
     *
     * which corresponds to approximately 100 kHz
     * with a 24 MHz clock.
     */
    PWM_1_Start();

    /*
     * Counter is started when a measurement is performed.
     */

    UART_1_PutString("\r\n");
    UART_1_PutString("========================================\r\n");
    UART_1_PutString(" PWM Frequency Generator and Measurement\r\n");
    UART_1_PutString("========================================\r\n");
    UART_1_PutString("Range: 100000 Hz - 1000000 Hz\r\n");

   while (1)
{
    UART_1_PutString("\r\nEnter frequency in Hz: ");

    requested_frequency = ReadFrequency();

    if ((requested_frequency < MIN_FREQUENCY) ||
        (requested_frequency > MAX_FREQUENCY))
    {
        UART_1_PutString(
            "ERROR: Frequency must be between "
            "100000 and 1000000 Hz.\r\n"
        );

        continue;
    }

    SetPWMFrequency(requested_frequency);

    measured_frequency = MeasureFrequency();

    char output[40];

    sprintf(output,
            "Requested frequency: %lu Hz\r\n",
            requested_frequency);
    UART_1_PutString(output);

    sprintf(output,
            "Measured frequency:  %lu Hz\r\n",
            measured_frequency);
    UART_1_PutString(output);
}
}