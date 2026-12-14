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
 Dual-Mode Custom HID Macro Pad - USB descriptors.

 The only structurally important change from the stock MLA hid_custom
 demo is the HID report descriptor (hid_rpt01, below): its Usage Page is
 0xFF00 (Vendor-Defined Page 1), NOT one of the standard HID usage pages
 (Generic Desktop / Keyboard / etc.). That is what tells the host OS's
 HID class driver "this is not a keyboard, mouse, or joystick - don't
 touch it", so it never gets intercepted as a keystroke/movement source.
 It still enumerates as a standard HID-class device (no custom driver or
 .inf needed on Windows/macOS/Linux), so any app using a HID library
 (Python: hidapi / hid) can open it by VID/PID and read/write the raw
 8-byte reports directly.
*******************************************************************************/

#ifndef __USB_DESCRIPTORS_C
#define __USB_DESCRIPTORS_C

/** INCLUDES *******************************************************/
#include "usb.h"
#include "usb_device_hid.h"

/** CONSTANTS ******************************************************/
#if defined(__18CXX)
#pragma romdata
#endif

/* Device Descriptor */
const USB_DEVICE_DESCRIPTOR device_dsc=
{
    0x12,    // Size of this descriptor in bytes
    USB_DESCRIPTOR_DEVICE,                // DEVICE descriptor type
    0x0200,                 // USB Spec Release Number in BCD format
    0x00,                   // Class Code (0 = defined by interface, i.e. HID)
    0x00,                   // Subclass code
    0x00,                   // Protocol code
    USB_EP0_BUFF_SIZE,          // Max packet size for EP0, see usb_config.h
    0x04D8,                 // Vendor ID (Microchip's - standard MLA demo
                             // convention for prototyping; get your own VID
                             // from usb.org before shipping a real product)
    0x004B,                 // Product ID - distinct from the stream-deck
                             // keyboard project's PID (0x0055) and from the
                             // stock hid_custom demo's PID (0x003F), so
                             // Windows treats this as a different device and
                             // doesn't reuse a stale driver/report-descriptor
                             // cache entry from either of those.
    0x0100,                 // Device release number in BCD format
    0x01,                   // Manufacturer string index
    0x02,                   // Product string index
    0x00,                   // Device serial number string index
    0x01                    // Number of possible configurations
};

/* Configuration 1 Descriptor */
const uint8_t configDescriptor1[]={
    /* Configuration Descriptor */
    0x09,//sizeof(USB_CFG_DSC),    // Size of this descriptor in bytes
    USB_DESCRIPTOR_CONFIGURATION,                // CONFIGURATION descriptor type
    0x29,0x00,            // Total length of data for this cfg
    1,                      // Number of interfaces in this cfg
    1,                      // Index value of this configuration
    0,                      // Configuration string index
    _DEFAULT | _SELF,               // Attributes, see usb_device.h
    50,                     // Max power consumption (2X mA)

    /* Interface Descriptor */
    0x09,//sizeof(USB_INTF_DSC),   // Size of this descriptor in bytes
    USB_DESCRIPTOR_INTERFACE,               // INTERFACE descriptor type
    0,                      // Interface Number
    0,                      // Alternate Setting Number
    2,                      // Number of endpoints in this intf
    HID_INTF,               // Class code (still the HID class - see comment above)
    0,     // Subclass code
    0,     // Protocol code
    0,                      // Interface string index

    /* HID Class-Specific Descriptor */
    0x09,//sizeof(USB_HID_DSC)+3,    // Size of this descriptor in bytes
    DSC_HID,                // HID descriptor type
    0x11,0x01,                 // HID Spec Release Number in BCD format (1.11)
    0x00,                   // Country Code (0x00 for Not supported)
    HID_NUM_OF_DSC,         // Number of class descriptors, see usbcfg.h
    DSC_RPT,                // Report descriptor type
    HID_RPT01_SIZE,0x00,//sizeof(hid_rpt01),      // Size of the report descriptor

    /* Endpoint Descriptor */
    0x07,/*sizeof(USB_EP_DSC)*/
    USB_DESCRIPTOR_ENDPOINT,    //Endpoint Descriptor
    CUSTOM_DEVICE_HID_EP | _EP_IN,                   //EndpointAddress
    _INTERRUPT,                       //Attributes
    0x08,0x00,                  //size: 8 bytes, matches INPUT_REPORT
    0x01,                        //Interval

    /* Endpoint Descriptor */
    0x07,/*sizeof(USB_EP_DSC)*/
    USB_DESCRIPTOR_ENDPOINT,    //Endpoint Descriptor
    CUSTOM_DEVICE_HID_EP | _EP_OUT,                   //EndpointAddress
    _INTERRUPT,                       //Attributes
    0x08,0x00,                  //size: 8 bytes, matches OUTPUT_REPORT
    0x01                        //Interval
};

//Language code string descriptor
const struct{uint8_t bLength;uint8_t bDscType;uint16_t string[1];}sd000={
sizeof(sd000),USB_DESCRIPTOR_STRING,{0x0409
}};

//Manufacturer string descriptor
const struct{uint8_t bLength;uint8_t bDscType;uint16_t string[15];}sd001={
sizeof(sd001),USB_DESCRIPTOR_STRING,
{'C','u','s','t','o','m',' ','F','i','r','m','w','a','r','e'
}};

//Product string descriptor
const struct{uint8_t bLength;uint8_t bDscType;uint16_t string[9];}sd002={
sizeof(sd002),USB_DESCRIPTOR_STRING,
{'M','a','c','r','o',' ','P','a','d'
}};

//Class specific descriptor - Vendor-Defined HID (Usage Page 0xFF00)
//
// Structure: one Input report and one Output report, each 8 bytes of
// plain vendor-defined byte fields (Usage Minimum/Maximum 1-8, Report
// Size 8 bits, Report Count 8). This mirrors app_device_custom_hid.h's
// INPUT_REPORT / OUTPUT_REPORT structs exactly - byte-for-byte, no
// Report ID prefix, no bitfield semantics defined at the HID-parser
// level (the host application interprets the 8 raw bytes itself, per
// the INPUT_REPORT/OUTPUT_REPORT struct layout).
const struct{uint8_t report[HID_RPT01_SIZE];}hid_rpt01={
{
    0x06, 0x00, 0xFF,       // Usage Page = 0xFF00 (Vendor Defined Page 1)
    0x09, 0x01,             // Usage (Vendor Usage 1)
    0xA1, 0x01,             // Collection (Application)
    0x19, 0x01,             //      Usage Minimum
    0x29, 0x08,             //      Usage Maximum        // 8 input bytes (1 matrix + 2 pot + 5 reserved)
    0x15, 0x00,             //      Logical Minimum (0)
    0x26, 0xFF, 0x00,       //      Logical Maximum (255)
    0x75, 0x08,             //      Report Size: 8-bit field size
    0x95, 0x08,             //      Report Count: eight 8-bit fields
    0x81, 0x00,             //      Input (Data, Array, Abs): INPUT_REPORT, 8 bytes
    0x19, 0x01,             //      Usage Minimum
    0x29, 0x08,             //      Usage Maximum        // 8 output bytes
    0x91, 0x00,             //      Output (Data, Array, Abs): OUTPUT_REPORT, 8 bytes
    0xC0}                   // End Collection
};


//Array of configuration descriptors
const uint8_t *const USB_CD_Ptr[]=
{
    (const uint8_t *const)&configDescriptor1
};

//Array of string descriptors
const uint8_t *const USB_SD_Ptr[]=
{
    (const uint8_t *const)&sd000,
    (const uint8_t *const)&sd001,
    (const uint8_t *const)&sd002
};

/** EOF usb_descriptors.c ***************************************************/

#endif
