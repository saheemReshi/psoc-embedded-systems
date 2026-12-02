#include "project.h"
#include <stdio.h>

int main(void)
{
    uint32 adc_value;
    
    char buffer[10];

    ADC_1_Start();
    UART_Start();
    ADC_1_StartConvert();

    for (;;)
    {
       if (ADC_1_IsEndConversion(ADC_1_RETURN_STATUS))
        {
        
            adc_value = ADC_1_GetResult32();
            
            sprintf(buffer, "%lu\r\n", adc_value);
            UART_PutString(buffer);
            UART_PutString("\r\n");
        }
    }
}
//for delsig adc, set the common option tab to single ended, for cfg1, keep continuous and 