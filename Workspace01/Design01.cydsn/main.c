#include <project.h> //#include "cydevice_trm.h" // uncomment to use macros CYREG_PRT2_DR, CYREG_PRT2_DM0,.. CYREG_PRT2_DM2

// Port 2 Register Addresses (PSoC 5LP):
// Data Register: CYREG_PRT2_DR = 0x40005120u
// Drive Mode 0 Register: CYREG_PRT2_DM0 = 0x40005122u
// Drive Mode 1 Register: CYREG_PRT2_DM1 = 0x40005123u
// Drive Mode 2 Register: CYREG_PRT2_DM2 = 0x40005124u

#define P2_DR (*(reg8 *)0x40005120u) // Port 2 Data Register
#define P2_DM0 (*(reg8 *)0x40005122u) // Port 2 Drive Mode 0
#define P2_DM1 (*(reg8 *)0x40005123u) // Port 2 Drive Mode 1
#define P2_DM2 (*(reg8 *)0x40005124u) // Port 2 Drive Mode 2

void P2_1_SetDriveModeStrong() {
    // Set P2.1 to Strong Drive (DM2:DM1:DM0 = 1:1:0)
    P2_DM0 &= ~(1 << 1); // DM0 = 0
    P2_DM1 |= (1 << 1); // DM1 = 1
    P2_DM2 |= (1 << 1); // DM2 = 1
}

void P2_1_Write(uint8 value) {
    if (value)
        P2_DR |= (1 << 1); // Set P2.1 high
    else
        P2_DR &= ~(1 << 1); // Set P2.1 low
}


int main() {
    CyGlobalIntEnable;
    P2_1_SetDriveModeStrong();
    CyDelay(10); // Allow hardware to settle

    // Quick test: toggle LED 5 times at 200ms
    for (int i = 0; i < 5; ++i) {
        P2_1_Write(1);
        CyDelay(200);
        P2_1_Write(0);
        CyDelay(200);
    }

    while (1) {
        P2_1_Write(1);
        CyDelay(1000);
        P2_1_Write(0);
        CyDelay(1000);
    }
}
