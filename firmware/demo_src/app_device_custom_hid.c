/*******************************************************************************
 Dual-Mode Custom HID Macro Pad - Vendor-Defined HID application layer

 Hardware (per the "System Architecture & Firmware Request" spec):
   - MCU: PIC18F4550 @ 48MHz (20MHz crystal + PLL) - see #pragma config in
     system.c, unchanged from the proven-working stream-deck project.
   - Digital: 8x switches, active-low 2x4 matrix.
       Rows:    RC0, RC1               (driven low one at a time, digital OUT)
       Columns: RB4, RB5, RB6, RB7     (pulled up to 5V externally, digital IN)
     REVISION (2026-08-28): rows were originally on RB0/RB1, but those are
     the PIC18F4550's *only* hardware I2C (MSSP) pins - SDA=RB0, SCL=RB1 -
     needed for the OLED added to the schematic. Moved to RC0/RC1 (both
     otherwise unused - T1OSO/T1CKI and T1OSI/CCP2/UOE alternate functions,
     neither used here) to free RB0/RB1 for hardware I2C.
   - Analog: 1x 10k pot on RA2/AN2 (10-bit result, right-justified).
   - PORTB must remain strictly digital - see APP_MacroPadHardwareInit().

 Non-blocking design: APP_DeviceCustomHIDTasks() is called once per main
 loop iteration and never spin-waits. The matrix scan, the ADC, the I2C
 engine, the OLED driver (i2c.c/ssd1306.c), and the nRF24L01+ wireless
 driver (added 2026-08-30 - see spi_bitbang.c/nrf24.c) each advance by at
 most one small step per call, so a single iteration is always cheap and
 never starves USBDeviceTasks()/USB interrupt servicing.

 Wireless: this board is the macro pad's PTX (transmitter) - a separate
 receiver dongle plugged into the PC (not part of this project) is meant
 to receive the same 8-byte INPUT_REPORT payload over the air. See
 nrf24.h for the radio config (channel/rate/address) and spi_bitbang.h
 for why the radio is bit-banged rather than using hardware MSSP (that's
 already committed to the OLED's I2C link).

 Lesson carried over from the stream-deck sibling project: do NOT gate
 report sending on an SOF-tick millisecond timer - that pattern was
 found to be unreliable in Proteus VSM (the gate could stay permanently
 closed). Reports are sent purely on a "did anything change" basis
 (deadband on the pot, any-bit-change on the matrix), which was the
 proven-working fix there and is used here from the start.
*******************************************************************************/

/** INCLUDES *******************************************************/
#include "usb.h"
#include "usb_device_hid.h"

#include <string.h>

#include "system.h"
#include "app_device_custom_hid.h"
#include "i2c.h"
#include "ssd1306.h"
#include "nrf24.h"

/** VARIABLES ******************************************************/
static INPUT_REPORT  inputReport;
static INPUT_REPORT  oldInputReport;
static OUTPUT_REPORT outputReport;

// Tracks what's currently drawn on the OLED, separate from oldInputReport
// (which tracks what was last sent over USB) - the display refresh is
// intentionally decoupled from USB send timing so a busy USB endpoint
// never delays the on-screen readout.
static uint8_t  oldDisplayedMatrixState = 0xFF;   // impossible value forces first draw
static uint16_t oldDisplayedPotValue    = 0xFFFF; // impossible value forces first draw

// Same idea, for the wireless (nRF24L01+) send - tracked independently so
// a busy SPI transfer never delays USB or the OLED, and vice versa.
static uint8_t  oldRadioMatrixState = 0xFF;
static uint16_t oldRadioPotValue    = 0xFFFF;

volatile USB_HANDLE USBOutHandle;
volatile USB_HANDLE USBInHandle;

// Minimum change in the raw 10-bit ADC reading before a new report is sent.
// Same value proven out on the sibling slider project; filters ADC/reference
// noise so a report isn't sent every single tick with the pot untouched.
#define POT_DEADBAND 4
#define ABS_DIFF(a, b) (((a) > (b)) ? ((a) - (b)) : ((b) - (a)))

/** MATRIX SCAN (non-blocking) **************************************/
typedef enum
{
    MATRIX_STATE_SCAN_ROW0 = 0,
    MATRIX_STATE_SCAN_ROW1
} MATRIX_SCAN_STATE;

static MATRIX_SCAN_STATE matrixScanState = MATRIX_STATE_SCAN_ROW0;
static uint8_t matrixRaw = 0;

#define ROW0_TRIS TRISCbits.TRISC0
#define ROW1_TRIS TRISCbits.TRISC1
#define ROW0_LAT  LATCbits.LATC0
#define ROW1_LAT  LATCbits.LATC1
#define COL4_PORT PORTBbits.RB4
#define COL5_PORT PORTBbits.RB5
#define COL6_PORT PORTBbits.RB6
#define COL7_PORT PORTBbits.RB7

// Advances the matrix scan by exactly one row per call (one state machine
// step). Switches are active-low: a pressed key pulls its (externally
// pulled-up) column low when its row is driven low. Result bit = 1 means
// pressed - i.e. already inverted to a natural "1 = pressed" convention.
// No anti-ghost diodes are assumed (none mentioned in the hardware spec),
// so simultaneous multi-key presses that share a row and column can ghost -
// normal/expected for a bare 2x4 resistor matrix and not a firmware bug.
static void MATRIX_ScanTasks(void)
{
    switch (matrixScanState)
    {
        case MATRIX_STATE_SCAN_ROW0:
            ROW1_TRIS = 1;      // Release Row1 (input / high-Z) first...
            ROW0_LAT  = 0;      // ...then drive Row0 low
            ROW0_TRIS = 0;

            matrixRaw = (uint8_t)((matrixRaw & 0xF0)
                      | ((COL4_PORT == 0) ? 0x01 : 0x00)
                      | ((COL5_PORT == 0) ? 0x02 : 0x00)
                      | ((COL6_PORT == 0) ? 0x04 : 0x00)
                      | ((COL7_PORT == 0) ? 0x08 : 0x00));

            matrixScanState = MATRIX_STATE_SCAN_ROW1;
            break;

        case MATRIX_STATE_SCAN_ROW1:
            ROW0_TRIS = 1;      // Release Row0 first...
            ROW1_LAT  = 0;      // ...then drive Row1 low
            ROW1_TRIS = 0;

            matrixRaw = (uint8_t)((matrixRaw & 0x0F)
                      | ((COL4_PORT == 0) ? 0x10 : 0x00)
                      | ((COL5_PORT == 0) ? 0x20 : 0x00)
                      | ((COL6_PORT == 0) ? 0x40 : 0x00)
                      | ((COL7_PORT == 0) ? 0x80 : 0x00));

            matrixScanState = MATRIX_STATE_SCAN_ROW0;
            break;
    }
}

/** ADC / POTENTIOMETER (non-blocking) ******************************/
typedef enum
{
    ADC_STATE_START = 0,
    ADC_STATE_WAIT
} ADC_SCAN_STATE;

static ADC_SCAN_STATE adcState = ADC_STATE_START;
static uint16_t potRaw = 0;

// Advances the ADC by one state per call - starts a conversion, then on a
// later call notices GO_nDONE has cleared and reads the result. Never
// spin-waits on GO_nDONE.
static void ADC_PotTasks(void)
{
    switch (adcState)
    {
        case ADC_STATE_START:
            ADCON0bits.GO_nDONE = 1;
            adcState = ADC_STATE_WAIT;
            break;

        case ADC_STATE_WAIT:
            if (ADCON0bits.GO_nDONE == 0)
            {
                potRaw = ((uint16_t)ADRESH << 8) | ADRESL;
                adcState = ADC_STATE_START;
            }
            break;
    }
}

/*********************************************************************
* Function: void APP_MacroPadHardwareInit(void);
*
* Overview: TRISx/ADCONx bring-up for the matrix and the potentiometer.
*   Called once at power-up from system.c, independent of USB state.
********************************************************************/
void APP_MacroPadHardwareInit(void)
{
    // --- Matrix: rows start released (input); columns are permanently
    // digital inputs. Columns are pulled up to 5V externally per the
    // hardware spec, so the PIC's internal PORTB weak pull-ups (RBPU,
    // INTCON2<7>) are deliberately left disabled (POR default) rather
    // than doubled up with the external resistors.
    // Rows are on RC0/RC1 (moved off RB0/RB1 on 2026-08-28 to free the
    // PIC's hardware I2C/MSSP pins - SDA=RB0, SCL=RB1 - for the OLED).
    TRISCbits.TRISC0 = 1;   // Row0 - released until MATRIX_ScanTasks drives it
    TRISCbits.TRISC1 = 1;   // Row1 - released until MATRIX_ScanTasks drives it
    TRISBbits.TRISB4 = 1;   // Col4 - digital input
    TRISBbits.TRISB5 = 1;   // Col5 - digital input
    TRISBbits.TRISB6 = 1;   // Col6 - digital input
    TRISBbits.TRISB7 = 1;   // Col7 - digital input

    // --- Potentiometer: RA2/AN2 as analog input.
    // REVISION: the board originally had a second pot (RV2) on RA0/AN0 -
    // that part has been removed, and the remaining pot (RV1) lives on
    // RA2/AN2 (same pin used by the sibling stream-deck project's first
    // slider). ADCON0/ADCON1 below were updated to match.
    TRISAbits.TRISA2 = 1;
    TRISAbits.TRISA0 = 1;   // RA0 is now unconnected (RV2 removed) - left as
                             // a plain input; harmless that PCFG below also
                             // makes it analog (see note).

    // ADCON1: PCFG3:0 = 1100 configures AN0, AN1, AND AN2 as analog; AN3-
    // AN12 - including AN8/RB2, AN9/RB3, AN10/RB1, AN11/RB0, and AN12/RB5,
    // all of which double up with PORTB on this part - stay digital. This
    // is what actually satisfies "PORTB must remain strictly digital": on
    // the PIC18F4550, five of the thirteen ADC channels physically live on
    // PORTB, so getting PCFG right is the whole ballgame, not just leaving
    // TRISB alone.
    //
    // NOTE: the PIC18F4550's PCFG bits only ever enable a contiguous block
    // of analog channels starting at AN0 - there is no PCFG value that
    // makes AN2 analog while leaving AN0/AN1 digital. So enabling AN2
    // unavoidably makes AN0 and AN1 analog too, even though nothing reads
    // them:
    //   - RA0 (former RV2 pin): now unconnected. A floating analog input
    //     is harmless - it just won't be sampled by this firmware.
    //   - RA1: on the sibling stream-deck board this pin was hard-tied to
    //     +5V for VBUS sensing. If that's also true here, driving it to a
    //     fixed 5V is fine as an analog input too (it just reads
    //     full-scale) - but if RA1 is doing something else as a digital
    //     signal on THIS board, that would be a real conflict. Worth a
    //     quick check of the schematic/Watch Window before relying on it.
    // This exact PCFG value (0x0C) was already verified working on the
    // sibling slider project this session.
    // VCFG1:VCFG0 = 00 -> VDD/VSS used as the ADC voltage references.
    ADCON1 = 0x0C;

    // ADCON2: right-justified result (ADFM=1), 4 TAD acquisition time,
    // Fosc/64 conversion clock (ADCS2:0 = 110). Fosc/64 is used
    // deliberately instead of the FRC internal RC clock - FRC was found
    // to hang GO_nDONE indefinitely in Proteus VSM's PIC18F4550 model on
    // the sibling slider project. Fosc/64 is reliable both in Proteus
    // and on real silicon at 48MHz.
    ADCON2 = 0xA6;

    // ADCON0: CHS3:0 = 0010 selects AN2 (the potentiometer's actual pin),
    // ADON = 1 enables the module, GO/DONE = 0 (idle - ADC_PotTasks()
    // starts the first conversion).
    ADCON0 = 0x09;

    matrixScanState = MATRIX_STATE_SCAN_ROW0;
    matrixRaw       = 0;
    adcState        = ADC_STATE_START;
    potRaw          = 0;

    memset(&inputReport, 0x00, sizeof(inputReport));
    memset(&oldInputReport, 0xFF, sizeof(oldInputReport)); // force first send

    // --- OLED (SSD1306, I2C): hardware MSSP init + display init sequence.
    // Both are non-blocking - I2C_Init() just configures the MSSP
    // peripheral, and SSD1306_Init() only resets state; the actual reset
    // pulse and init command sequence are driven by OLED_Tasks(), called
    // every tick from APP_DeviceCustomHIDTasks() below.
    I2C_Init();
    SSD1306_Init();
    oldDisplayedMatrixState = 0xFF;
    oldDisplayedPotValue    = 0xFFFF;

    // --- nRF24L01+ (wireless, PTX role): bit-banged SPI init + the radio's
    // own register init sequence. Also non-blocking - NRF24_Init() just
    // starts the datasheet's ~100ms power-on wait; the actual register
    // writes are driven by NRF24_Tasks(), called every tick below.
    NRF24_Init();
    oldRadioMatrixState = 0xFF;
    oldRadioPotValue    = 0xFFFF;
}

/*********************************************************************
* Function: void APP_DeviceCustomHIDInitialize(void);
*
* Overview: Arms the HID endpoints. Called on every EVENT_CONFIGURED,
*   i.e. every time the host (re)configures the device.
********************************************************************/
void APP_DeviceCustomHIDInitialize(void)
{
    USBInHandle  = 0;
    USBOutHandle = 0;

    USBEnableEndpoint(CUSTOM_DEVICE_HID_EP, USB_IN_ENABLED | USB_OUT_ENABLED | USB_HANDSHAKE_ENABLED | USB_DISALLOW_SETUP);

    // Arm the OUT endpoint so the host can send us an 8-byte output report
    // (reserved for future use - see OUTPUT_REPORT / APP_DeviceCustomHIDTasks).
    USBOutHandle = (volatile USB_HANDLE)HIDRxPacket(CUSTOM_DEVICE_HID_EP, (uint8_t*)&outputReport, sizeof(outputReport));

    memset(&oldInputReport, 0xFF, sizeof(oldInputReport)); // force a report right after (re)configuration
}

/*********************************************************************
* Function: void APP_DeviceCustomHIDTasks(void);
*
* Overview: Non-blocking main-loop task. One call = one step:
*   - advance the matrix scan state machine
*   - advance the ADC state machine
*   - if the host has sent us an OUTPUT_REPORT, consume it (currently a
*     no-op stub - reserved for future OLED/status commands) and re-arm
*     the OUT endpoint
*   - if the matrix or pot value changed enough, send a new INPUT_REPORT
********************************************************************/
void APP_DeviceCustomHIDTasks(void)
{
    if (USBGetDeviceState() < CONFIGURED_STATE)
    {
        return;
    }

    if (USBIsDeviceSuspended() == true)
    {
        return;
    }

    // --- Advance every non-blocking peripheral state machine by one step.
    // None of these block, so this call is always cheap and safe to make
    // every single main-loop iteration alongside USBDeviceTasks().
    MATRIX_ScanTasks();
    ADC_PotTasks();
    OLED_Tasks();          // SSD1306 status readout over I2C
    NRF24_Tasks();         // nRF24L01+ wireless report TX over bit-banged SPI

    inputReport.matrixState = matrixRaw;
    inputReport.potValue    = potRaw;

    // --- Host -> device output report (reserved for future use) -------
    if (HIDRxHandleBusy(USBOutHandle) == false)
    {
        switch (outputReport.command)
        {
            // No commands defined yet. Add cases here as future features
            // (OLED text, wireless mode select, status LED, ...) are added.
            default:
                break;
        }

        USBOutHandle = HIDRxPacket(CUSTOM_DEVICE_HID_EP, (uint8_t*)&outputReport, sizeof(outputReport));
    }

    // --- Device -> host input report, sent only when something changed -
    if (HIDTxHandleBusy(USBInHandle) == false)
    {
        bool matrixChanged = (inputReport.matrixState != oldInputReport.matrixState);
        bool potChanged    = (ABS_DIFF(inputReport.potValue, oldInputReport.potValue) >= POT_DEADBAND);

        if (matrixChanged || potChanged)
        {
            oldInputReport = inputReport;
            USBInHandle = HIDTxPacket(CUSTOM_DEVICE_HID_EP, (uint8_t*)&inputReport, sizeof(inputReport));
        }
    }

    // --- OLED status readout - deliberately independent of USB send
    // timing above (a busy USB endpoint should never delay the on-screen
    // readout, and vice versa). Same deadband as the USB report so the
    // display doesn't redraw on every single LSB of ADC noise.
    if (OLED_IsReady())
    {
        bool oledMatrixChanged = (inputReport.matrixState != oldDisplayedMatrixState);
        bool oledPotChanged    = (ABS_DIFF(inputReport.potValue, oldDisplayedPotValue) >= POT_DEADBAND);

        if (oledMatrixChanged || oledPotChanged)
        {
            oldDisplayedMatrixState = inputReport.matrixState;
            oldDisplayedPotValue    = inputReport.potValue;

            // Pages 0/1/2 (contiguous, no blank spacer line between them) -
            // the framebuffer only buffers SSD1306_BUF_PAGES=3 pages to fit
            // the PIC18F4550's 1024-byte RAM budget (see ssd1306.h), so
            // page 3+ isn't available. Lines sit directly against each
            // other rather than having a blank page of gap.
            SSD1306_DrawString(0, 0, "MACRO PAD");
            SSD1306_DrawString(0, 1, "POT:");
            SSD1306_DrawUInt(30, 1, inputReport.potValue, 4);

            // First-pass key readout: which of the 8 keys are pressed,
            // shown as 2 hex digits (bit N = key N). Swap this for a
            // per-key label layout once you've decided what each key does.
            SSD1306_DrawString(0, 2, "KEYS:");
            {
                static const char hexDigits[] = "0123456789ABCDEF";
                char hexBuf[3];
                hexBuf[0] = hexDigits[(inputReport.matrixState >> 4) & 0x0F];
                hexBuf[1] = hexDigits[inputReport.matrixState & 0x0F];
                hexBuf[2] = '\0';
                SSD1306_DrawString(40, 2, hexBuf);
            }

            OLED_RequestFlush();
        }
    }

    // --- Wireless (nRF24L01+) report TX - same change-detection pattern as
    // USB/OLED above, tracked independently so a busy SPI transfer never
    // delays USB or the display, and vice versa. Sends the exact same bytes
    // as the wired USB INPUT_REPORT, so a receiver dongle built around the
    // same struct decodes both paths identically.
    if (NRF24_IsReady() && NRF24_IsIdle())
    {
        bool radioMatrixChanged = (inputReport.matrixState != oldRadioMatrixState);
        bool radioPotChanged    = (ABS_DIFF(inputReport.potValue, oldRadioPotValue) >= POT_DEADBAND);

        if (radioMatrixChanged || radioPotChanged)
        {
            oldRadioMatrixState = inputReport.matrixState;
            oldRadioPotValue    = inputReport.potValue;
            NRF24_SendPacket((const uint8_t *)&inputReport);
        }
    }
}

/*******************************************************************************
 End of File
*/
