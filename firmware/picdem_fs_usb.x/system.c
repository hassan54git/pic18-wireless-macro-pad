/*******************************************************************************
Copyright 2016 Microchip Technology Inc. (www.microchip.com)

Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at

    http://www.apache.org/licenses/LICENSE-2.0

Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.

To request to license the code under the MLA license (www.microchip.com/mla_license),
please contact mla_licensing@microchip.com
*******************************************************************************/

/*******************************************************************************
 Adapted for the Dual-Mode Custom HID Macro Pad project. The original
 hid_custom demo's SYSTEM_Initialize() called into the MLA's PICDEM FS USB
 board-support LED/button/ADC helpers (LED_Enable/BUTTON_Enable/ADC_Enable),
 which configure whatever pins io_mapping.h maps LED_D1/LED_D2/BUTTON_S2/
 ADC_CHANNEL_POTENTIOMETER to on that *reference* board - not necessarily
 harmless on this custom board's pinout. Those calls have been removed and
 replaced with a single call into our own hardware init
 (APP_MacroPadHardwareInit(), in app_device_custom_hid.c), which sets up
 exactly the pins this board actually uses: the 2x4 matrix on PORTB and the
 potentiometer on RA0/AN0.

 The #pragma config block below is UNCHANGED from the proven-working
 stream-deck sibling project (same 48MHz USB operation: 20MHz crystal + PLL).
*******************************************************************************/

#include <xc.h>
#include "system.h"
#include "usb.h"
#include "app_device_custom_hid.h"

/** CONFIGURATION Bits **********************************************/
#pragma config PLLDIV   = 5         // (20 MHz crystal on this board)
#pragma config CPUDIV   = OSC1_PLL2
#pragma config USBDIV   = 2         // Clock source from 96MHz PLL/2
#pragma config FOSC     = HSPLL_HS
#pragma config FCMEN    = OFF
#pragma config IESO     = OFF
#pragma config PWRT     = OFF
#pragma config BOR      = ON
#pragma config BORV     = 3
#pragma config VREGEN   = ON      //USB Voltage Regulator
#pragma config WDT      = OFF
#pragma config WDTPS    = 32768
#pragma config MCLRE    = ON
#pragma config LPT1OSC  = OFF
#pragma config PBADEN   = OFF
#pragma config STVREN   = ON
#pragma config LVP      = OFF
#pragma config XINST    = OFF       // Extended Instruction Set
#pragma config CP0      = OFF
#pragma config CP1      = OFF
#pragma config CPB      = OFF
#pragma config WRT0     = OFF
#pragma config WRT1     = OFF
#pragma config WRTB     = OFF       // Boot Block Write Protection
#pragma config WRTC     = OFF
#pragma config EBTR0    = OFF
#pragma config EBTR1    = OFF
#pragma config EBTRB    = OFF


/*********************************************************************
* Function: void SYSTEM_Initialize( SYSTEM_STATE state )
*
* Overview: Initializes the system.
*
* PreCondition: None
*
* Input:  SYSTEM_STATE - the state to initialize the system into
*
* Output: None
*
********************************************************************/
void SYSTEM_Initialize( SYSTEM_STATE state )
{
    switch(state)
    {
        case SYSTEM_STATE_USB_START:
            // Matrix + potentiometer TRISx/ADCONx bring-up. Deliberately
            // NOT tied to USB enumeration state - the matrix/ADC hardware
            // is brought up once at power-on regardless of whether a host
            // has configured the device yet.
            APP_MacroPadHardwareInit();
            break;

        case SYSTEM_STATE_USB_SUSPEND:
            break;

        case SYSTEM_STATE_USB_RESUME:
            break;
    }
}


#if(__XC8_VERSION < 2000)
    #define INTERRUPT interrupt
#else
    #define INTERRUPT __interrupt()
#endif

void INTERRUPT SYS_InterruptHigh(void)
{
    #if defined(USB_INTERRUPT)
        USBDeviceTasks();
    #endif
}
