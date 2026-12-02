#include "project.h"
#include "stdio.h"

int array[3][5] = {
    {10, 20, 30, 40, 50},
    {60, 70, 80, 90, 100},
    {110, 120, 130, 140, 150}
};

char tx_buffer[100]; // Ensure buffer is large enough

void print_array_uart(void) {
    for (int i = 0; i < 3; i++) 
    {
        
        int offset = 0; // Tracks the current write position in the buffer
        
        for (int j = 0; j < 5; j++) {
            // sprintf returns the number of characters written
            // tx_buffer + offset moves the pointer to the end of the existing string
            offset += sprintf(tx_buffer + offset, "%d,", array[i][j]);
        }
        
        // Append the newline character at the very end of the row string
        sprintf(tx_buffer + offset, "\r\n");
        
        // Send the complete formatted row over UART
        UART_1_PutString(tx_buffer); 
    }
}




int main(void)
{
    CyGlobalIntEnable; /* Enable global interrupts. */
    UART_1_Start();
    /* Place your initialization/startup code here (e.g. MyInst_Start()) */
    
    print_array_uart();

    for(;;)
    {
             
    }
}
