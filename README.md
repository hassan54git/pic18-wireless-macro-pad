# Wireless USB Macro Pad (PIC18F4550)

A customizable macro pad built on a **PIC18F4550** microcontroller, written in **embedded C** (Microchip XC8, MPLAB X) and designed and verified in **Proteus VSM** simulation.

It started as a 2×4 "stream deck" that showed up as a standard USB keyboard and joystick. This version turns it into a **vendor-defined USB HID device** with its own **OLED display** and an **nRF24L01+ wireless radio**, so a custom desktop app can read the keys and the dial and send commands back.

## Features

- **Vendor-defined USB HID** (Usage Page `0xFF00`): it enumerates as a normal HID device with no custom driver, but the OS doesn't treat it as a keyboard, so a host app can read and write raw reports.
- **2×4 key matrix** with diode anti-ghosting, scanned row by row.
- **Potentiometer dial** on a 10-bit ADC, with a deadband so only real changes are sent.
- **SSD1306 128×64 OLED** over hardware I2C. The framebuffer is cut to 3 pages so it fits in the chip's 1 KB of RAM.
- **nRF24L01+ radio** over bit-banged SPI, since the chip's single MSSP module is already used for I2C.
- **Fully non-blocking firmware.** Every driver is a state machine that advances one small step per call, so the USB stack is never starved.

## How it fits together

```
 2x4 key matrix ──scan──┐                         ┌──USB (8-byte reports)──▶ PC host app
                        ├──▶  PIC18F4550 @ 48 MHz ├──I2C (hardware MSSP)───▶ SSD1306 OLED
 10k potentiometer ─ADC─┘   (non-blocking state   └──SPI (bit-banged)─────▶ nRF24L01+ radio
                              machines, XC8)
```

### Report format

| Report | Size | Contents |
|---|---|---|
| `INPUT_REPORT` (device → host) | 8 bytes | `matrixState` (1 byte, bit N = key N pressed), `potValue` (uint16), 5 reserved |
| `OUTPUT_REPORT` (host → device) | 8 bytes | `command` (1 byte), 7 reserved (reserved for future commands) |

The radio sends the same 8-byte input report over the air.

## Hardware

| Part | Connection |
|---|---|
| MCU | PIC18F4550, 20 MHz crystal + PLL → 48 MHz |
| USB | RC4 / RC5 (D− / D+) |
| Key matrix | rows RC0–RC1 (driven low one at a time), columns RB4–RB7 with 10k pull-ups |
| Potentiometer | RA2 / AN2 |
| OLED (SSD1306, I2C 0x3C) | SDA RB0, SCL RB1, RES RD0 |
| nRF24L01+ | CE RD1, CSN RD2, SCK RD3, MOSI RD4, MISO RD5 |

## Repository layout

```
firmware/
├── demo_src/               Application code
│   ├── app_device_custom_hid.c/.h   Matrix scan, ADC, USB reports, OLED redraw, radio send
│   ├── usb_descriptors.c            Vendor-defined HID report descriptor
│   ├── usb_config.h                 USB stack configuration
│   ├── i2c.c/.h                     Non-blocking I2C master (100 kHz)
│   ├── ssd1306.c/.h                 OLED driver, framebuffer and 5×7 font
│   ├── spi_bitbang.c/.h             Non-blocking SPI (mode 0), one clock edge per call
│   ├── nrf24.c/.h                   nRF24L01+ driver (transmitter role)
│   └── main.c, usb_events.c, app_led_usb_status.c/.h
└── picdem_fs_usb.x/        MPLAB X project (config bits in system.c)
```

## Building

1. Install **MPLAB X** and the **XC8** compiler.
2. Install the **Microchip Libraries for Applications (MLA) v2018_11_26**. This project uses its USB device stack.
3. Place this `firmware` folder at `mla/v2018_11_26/apps/usb/device/macro_pad_vendor_hid/firmware/`, so the project can find the MLA framework files.
4. Open `firmware/picdem_fs_usb.x` in MPLAB X and build.
5. In Proteus, load the generated `.hex` onto the PIC18F4550 and run the simulation. The Proteus USB Analyzer shows the reports.

When you add a source file, also add it to `nbproject/configurations.xml`, or MPLAB X won't compile it.

## Credits and license

Based on the `hid_custom` USB device demo from Microchip's MLA, which is licensed under the Apache License 2.0. The original Microchip copyright notices are kept in the source files. Application code, drivers and the report design by **Hassan Jifri**.
