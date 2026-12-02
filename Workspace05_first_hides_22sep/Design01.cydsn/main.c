#include "project.h"
#include <stdio.h>

int main(void)
{
    uint16 adc_value;
    
    char buffer[10];

    ADC_Start();
    UART_Start();
    ADC_StartConvert();

    for (;;)
    {
        if (ADC_IsEndConversion(ADC_RETURN_STATUS))
        {
            adc_value = ADC_GetResult16();
            
            sprintf(buffer, "%d\r\n", adc_value);
            UART_PutString(buffer);
            UART_PutString("\r\n");
        }
    }
}


/*

EXP2:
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



EXP3:
#include "project.h"

uint8 sine_table[64] =
{
    128, 140, 153, 165, 177, 188, 198, 208,
    218, 226, 234, 241, 247, 251, 254, 255,
    255, 255, 254, 251, 247, 241, 234, 226,
    218, 208, 198, 188, 177, 165, 153, 140,
    128, 115, 102,  90,  78,  67,  57,  47,
     37,  29,  21,  14,   8,   4,   1,   0,
      0,   0,   1,   4,   8,  14,  21,  29,
     37,  47,  57,  67,  78,  90, 102, 115
};

/*uint8 sine_table[16] =
{
    0, 0, 0, 0,
    0, 0, 0, 0,
    255, 255, 255, 255,
    255, 255, 255, 255
    }; */
/*

int main(void)
{
    uint8 i = 0;

    VDAC8_1_Start();

    for(;;)
    {
        VDAC8_1_SetValue(sine_table[i]);

        i++;
        
        if(i >= 64)
        {
            i = 0;
        }
    }
}
*/