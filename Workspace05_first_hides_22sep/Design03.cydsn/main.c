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
  

uint8 square_table[16] =
{
    0, 0, 0, 0,
    0, 0, 0, 0,
    255, 255, 255, 255,
    255, 255, 255, 255
    }; 

//changing the range in vdac changes the total range, 
// if 4mv per bit => max is 4*255 ie 1V
// if 16 mv per bit => approx 4V

int main(void)
{
    uint8 i = 0;

    VDAC8_1_Start();

    for(;;)
    {
        VDAC8_1_SetValue(square_table[i]);
        i++;
        i = (i)%16;
        /*
        i++;
        
        if(i >= 64)
        {
            i = 0;
        }
        */
    }
}