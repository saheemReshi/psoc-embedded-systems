/*
Student#1: Saheem Showkat Reshi, IMT2023051, Showkat.Saheem@iiitb.ac.in
Student#2: Mohammed Ibrahim, IMT2023112, Mohammed.Ibrahim@iiitb.ac.in

We put debouncer also in the top-design but didn't actually use it. We were not sure if we could 
use that block due to sir's instructions on LMS. The brightness control is working perfectly without it.
*/

#include "project.h"

/*
 * ============================================================
 * Software PWM parameters
 * ============================================================
 *
 * Tclk       = software PWM clock period
 * PWM_PERIOD = number of Tclk intervals in one PWM period
 *
 * Example:
 *
 * Tclk = 100 us
 * PWM_PERIOD = 100
 *
 * PWM period = 100 * 100 us = 10 ms
 * PWM frequency = 100 Hz
 */

#define PWM_STEP_US        100
#define PWM_PERIOD     100


/*
 * Brightness:
 *
 * 0  -> 0%
 * 1  -> 10%
 * 2  -> 20%
 * ...
 * 10 -> 100%
 */

volatile uint8 brightness_level = 0;

/*
 * 1 = increasing
 * 0 = decreasing
 */
volatile uint8 increasing = 1;


/*
 * ============================================================
 * Switch ISR
 * ============================================================
 */
CY_ISR(switch_isr_led)
{
    /*
     * Increase brightness
     */
    if (increasing)
    {
        if (brightness_level < 10)
        {
            brightness_level++;
        }

        /*
         * At 100%, change direction
         */
        if (brightness_level == 10)
        {
            increasing = 0;
        }
    }

    /*
     * Decrease brightness
     */
    else
    {
        if (brightness_level > 0)
        {
            brightness_level--;
        }

        /*
         * At 0%, change direction
         */
        if (brightness_level == 0)
        {
            increasing = 1;
        }
    }

    /*
     * Clear switch interrupt
     */
    S_1_ClearInterrupt();
}


/*
 * ============================================================
 * MAIN
 * ============================================================
 */
int main(void)
{
    uint16 pwm_count;
    uint16 duty_cycle;

    CyGlobalIntEnable;

    /*
     * Start switch interrupt
     */
    isr_1_StartEx(switch_isr_led);

    /*
     * Initially LED = OFF
     */
    LED_1_Write(0);

    for(;;)
    {
        /*
         * ----------------------------------------------------
         * Calculate duty cycle from brightness level
         * ----------------------------------------------------
         *
         * brightness_level = 0  -> duty = 0%
         * brightness_level = 1  -> duty = 10%
         * brightness_level = 2  -> duty = 20%
         * ...
         * brightness_level = 10 -> duty = 100%
         */
        duty_cycle = brightness_level * 10;


        /*
         * ----------------------------------------------------
         * Software PWM
         * ----------------------------------------------------
         *
         * pwm_count represents the current position
         * within one PWM period.
         *
         * pwm_count = 0 ... 99
         */
        for (pwm_count = 0;
             pwm_count < PWM_PERIOD;
             pwm_count++)
        {
            /*
             * Convert duty cycle into ON time.
             *
             * Example:
             *
             * duty_cycle = 30
             *
             * LED ON:
             *     pwm_count < 30
             *
             * LED OFF:
             *     pwm_count >= 30
             */
            if (pwm_count < duty_cycle)
            {
                LED_1_Write(1);
            }
            else
            {
                LED_1_Write(0);
            }

            /*
             * Wait one software PWM step
                100 slots×100μs=10ms (the actual pwm period)
             */
            CyDelayUs(PWM_STEP_US);
        }
    }
}