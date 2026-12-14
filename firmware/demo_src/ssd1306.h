/*******************************************************************************
 SSD1306 128x64 OLED driver (I2C mode), non-blocking.

 Wiring (per the Proteus schematic and project notes):
   BS2=GND, BS1=VDD, BS0=GND  -> selects I2C interface mode
   D0 -> SCL (PIC RB1), D1+D2 tied together -> SDA (PIC RB0)
   D/C -> GND (I2C address 0x3C), CS -> GND, E(RD)/R-W(WR) -> GND, D3-D7 -> GND
   RES -> ASSUMED wired to a spare GPIO (RD0) for a controlled reset pulse
          at startup. If RES was instead tied directly to VDD on your
          schematic, that's fine too - just skip/ignore the reset pulse
          this driver issues (driving RD0 has no effect on a pin that
          isn't actually connected to RES). Let me know if you wired it
          differently and this needs adjusting.

 Non-blocking design: OLED_Tasks() must be called every main-loop tick
 (same as MATRIX_ScanTasks()/ADC_PotTasks() in app_device_custom_hid.c)
 and never blocks - it queues work onto the non-blocking I2C engine
 (i2c.h) and waits for it to finish, one micro-step per call.
*******************************************************************************/

#ifndef SSD1306_H
#define SSD1306_H

#include <stdint.h>
#include <stdbool.h>

#define SSD1306_I2C_ADDR   0x3C   // D/C (SA0) tied to GND per the schematic

#define SSD1306_WIDTH      128
#define SSD1306_HEIGHT     64
#define SSD1306_PAGES      (SSD1306_HEIGHT / 8)   // 8 pages of 8 rows each (full physical panel)

// --- RAM-driven limit: only the top SSD1306_BUF_PAGES pages are actually
// buffered in RAM and pushed to the display. -------------------------------
// The PIC18F4550 has only 1024 bytes of General Purpose RAM (its other 1024
// bytes are dedicated dual-port USB RAM, not usable for ordinary C
// variables) - a full-screen framebuffer would need 1 + 128*8 = 1025 bytes,
// which literally cannot fit even if every other byte of GPR were free (it
// can't - the USB stack, inputReport/outputReport, matrix/ADC state, and
// the call stack all need some of that 1024 bytes too). That's exactly the
// linker error this was cut down to fix: "could not find space (1025
// bytes) for variable _framebuffer".
//
// This app only ever draws 3 lines of status text (page 0/1/2), so the
// framebuffer is sized to just those 3 pages: 1 + 128*3 = 385 bytes -
// comfortably inside the 1024-byte budget alongside everything else.
// SSD1306_SetPixel()/SSD1306_DrawChar() reject anything at page >=
// SSD1306_BUF_PAGES, and the flush address-window commands only ever set
// page range 0..(SSD1306_BUF_PAGES-1). If more on-screen area is ever
// needed later, raise this (up to SSD1306_PAGES) only after checking the
// MPLAB X memory summary shows enough free GPR for the larger buffer.
#define SSD1306_BUF_PAGES  3

// One-time setup. Call once at startup (e.g. from APP_MacroPadHardwareInit()).
// Does NOT block - it just resets internal state; the actual reset pulse
// and init command sequence are driven by OLED_Tasks() over subsequent calls.
void SSD1306_Init(void);

// Non-blocking - call every main-loop tick, alongside MATRIX_ScanTasks()/
// ADC_PotTasks()/I2C_Tasks().
void OLED_Tasks(void);

// True once the startup reset+init sequence has completed and the display
// is ready to accept draw/flush requests.
bool OLED_IsReady(void);

// --- Drawing (writes into the in-RAM framebuffer only - nothing reaches
// the physical display until OLED_RequestFlush() is called and OLED_Tasks()
// gets a chance to push it over I2C) ---
void SSD1306_Clear(void);
void SSD1306_SetPixel(uint8_t x, uint8_t y, bool on);

// Draws one character as a 5x8 cell (5 font columns + 1 blank spacing
// column) at (x, page). page must be 0..(SSD1306_BUF_PAGES-1) - see the
// RAM-budget note above; anything higher is silently rejected, since it
// isn't backed by the (deliberately shrunk) framebuffer. Only the
// characters covered by SSD1306Font5x7[] (see ssd1306.c) render
// correctly - anything else is skipped. NOTE: this font table is
// reproduced from memory of the classic widely-used 5x7 bitmap font, not
// independently verified byte-for-byte - if any character looks wrong on
// the real display, flag it and it can be fixed glyph-by-glyph.
void SSD1306_DrawChar(uint8_t x, uint8_t page, char c);
void SSD1306_DrawString(uint8_t x, uint8_t page, const char *str);

// Renders a right-justified unsigned integer (0-65535) into a fixed
// digitCount-wide field, useful for a stable-width live readout (e.g. the
// pot value) that doesn't jitter in width as digits change.
void SSD1306_DrawUInt(uint8_t x, uint8_t page, uint16_t value, uint8_t digitCount);

// Marks the framebuffer dirty so OLED_Tasks() pushes the whole thing to
// the display at its next opportunity. Cheap to call - if a flush is
// already pending/in-progress, this is a no-op (the pending flush will
// pick up whatever is in the framebuffer once it actually runs).
void OLED_RequestFlush(void);

#endif //SSD1306_H
