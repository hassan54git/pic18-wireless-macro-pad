/*******************************************************************************
 Dual-Mode Custom HID Macro Pad - Vendor-Defined HID application layer

 Based on Microchip's MLA hid_custom demo, rewritten for a custom
 PIC18F4550 macro pad:
   - 8x mechanical switches, active-low 2x4 matrix (rows RC0/RC1,
     columns RB4-RB7, columns pulled up to 5V externally). Rows live on
     RC0/RC1 rather than RB0/RB1 because RB0/RB1 are this chip's only
     hardware I2C (MSSP) pins - SDA=RB0, SCL=RB1 - reserved for the OLED.
   - 1x 10k potentiometer on RA2/AN2
   - Vendor-Defined HID Usage Page (0xFF00) so Windows/macOS/Linux do NOT
     claim this device as a keyboard, mouse, or joystick - it shows up
     as a generic HID device that only a matching application (e.g. a
     Python script using hidapi) will talk to.

 Reserved for future work (NOT implemented here): SSD1306 OLED over I2C,
 nRF24L01+ over hardware SPI. See the comments in APP_DeviceCustomHIDTasks()
 for where those task calls should be added later.
*******************************************************************************/

#ifndef APP_DEVICE_CUSTOM_HID_H
#define APP_DEVICE_CUSTOM_HID_H

#include <stdint.h>

/** REPORT STRUCTS *****************************************************
 * Both reports are fixed at 8 bytes. A fixed, generous size keeps the
 * HID report descriptor simple and leaves headroom for the fields called
 * out as "future" in the hardware spec (e.g. a second ADC channel for
 * battery-voltage monitoring) without having to touch the descriptor
 * again - just start filling in bytes that are "reserved" today.
 *************************************************************************/

// Device -> Host
typedef struct __attribute__((packed))
{
    uint8_t  matrixState;   // Bit N (0-7) = 1 if switch N is currently pressed.
                             // Bits 0-3 = Row0 (RC0) x Col4..Col7 (RB4..RB7)
                             // Bits 4-7 = Row1 (RC1) x Col4..Col7 (RB4..RB7)
    uint16_t potValue;      // 10-bit ADC result from RA0/AN0, right-justified
                             // (0-1023). Sent little-endian (LSB first) same
                             // as ADRESL:ADRESH.
    uint8_t  reserved[5];   // Zero-filled today. Reserved for a second ADC
                             // channel (future battery-voltage monitoring),
                             // an OLED/wireless status byte, and a rolling
                             // sequence counter, without needing a new
                             // report descriptor.
} INPUT_REPORT;             // 8 bytes total - matches HID_INT_IN_EP_SIZE

// Host -> Device
typedef struct __attribute__((packed))
{
    uint8_t command;        // Reserved for future host->device commands
                             // (e.g. write OLED text, set an LED). 0 = no-op.
    uint8_t reserved[7];
} OUTPUT_REPORT;            // 8 bytes total - matches HID_INT_OUT_EP_SIZE

/*********************************************************************
* Function: void APP_MacroPadHardwareInit(void);
*
* Overview: One-time hardware bring-up: TRISx/ADCONx for the matrix and
*           the potentiometer. Called once from system.c at power-up,
*           independent of USB enumeration state.
********************************************************************/
void APP_MacroPadHardwareInit(void);

/*********************************************************************
* Function: void APP_DeviceCustomHIDInitialize(void);
*
* Overview: Arms the HID IN/OUT endpoints and resets report state.
*           Called every time the device is (re)configured by the host.
********************************************************************/
void APP_DeviceCustomHIDInitialize(void);

/*********************************************************************
* Function: void APP_DeviceCustomHIDTasks(void);
*
* Overview: Non-blocking main-loop task: advances the matrix scan and
*           ADC state machines by one step, and sends a new IN report
*           when the matrix or the pot value has changed.
********************************************************************/
void APP_DeviceCustomHIDTasks(void);

#endif //APP_DEVICE_CUSTOM_HID_H
