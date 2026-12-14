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
 Stubbed out for the Dual-Mode Custom HID Macro Pad project.

 The original hid_custom demo used this file to blink an LED
 (LED_USB_DEVICE_STATE, i.e. "LED_D1") to show USB connection status. That
 macro resolves to whatever pin io_mapping.h/the bsp headers map to on the
 reference PICDEM FS USB board - not a pin this custom board is known to
 have wired the same way, and since APP_MacroPadHardwareInit() no longer
 calls LED_Enable() for it, driving it here would be touching an
 unconfigured/unknown pin for no benefit.

 usb_events.c still calls APP_LEDUpdateUSBStatus() on every SOF/suspend/
 resume event, so the function is kept (as a no-op) rather than deleting
 the file, to avoid touching the project file list. If/when the OLED
 (SSD1306) is wired up, this is a natural place to show USB connection
 status on-screen instead of via a discrete LED.
*******************************************************************************/

#include <stdint.h>
#include "system.h"
#include "usb_device.h"

void APP_LEDUpdateUSBStatus(void)
{
    // Intentionally empty - see comment block above.
}

/*******************************************************************************
 End of File
*/
