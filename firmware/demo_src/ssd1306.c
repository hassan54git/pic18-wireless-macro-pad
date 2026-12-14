/*******************************************************************************
 SSD1306 128x64 OLED driver (I2C mode), non-blocking. See ssd1306.h.
*******************************************************************************/

#include <xc.h>
#include <string.h>
#include "ssd1306.h"
#include "i2c.h"

// --- RES pin (see the wiring note in ssd1306.h) ---------------------------
#define OLED_RES_TRIS TRISDbits.TRISD0
#define OLED_RES_LAT  LATDbits.LATD0

// --- Framebuffer -----------------------------------------------------------
// Byte [0] is reserved for the I2C "data" control byte (0x40, Co=0/D-C=1)
// so the whole array can be handed to I2C_WriteQueue() in one shot without
// needing to prepend/copy anything. Bytes [1..] are the actual pixel
// data: page-major, then column - framebuffer[1 + page*128 + x], bit b of
// that byte = pixel at row (page*8 + b).
//
// Sized to SSD1306_BUF_PAGES (not the full SSD1306_PAGES=8), because the
// PIC18F4550 only has 1024 bytes of General Purpose RAM and a full-screen
// buffer (1025 bytes) does not fit - see the note in ssd1306.h. 3 pages =
// 385 bytes, enough for this app's 3 lines of status text.
static uint8_t framebuffer[1 + (SSD1306_WIDTH * SSD1306_BUF_PAGES)];
#define FB_PIXELS (&framebuffer[1])

static volatile bool oledDirty = false;
static bool oledReady = false;

// --- Init command sequence --------------------------------------------------
// Byte [0] is the I2C "command stream" control byte (0x00, Co=0/D-C=0).
// Standard SSD1306 128x64 init sequence (internal charge pump, since
// nothing on this board supplies an external 7.5V panel rail) - this
// exact sequence is the one nearly every SSD1306 driver library uses.
static const uint8_t oledInitCmds[] = {
    0x00,                     // control byte: command stream
    0xAE,                     // Display OFF
    0xD5, 0x80,                // Display clock divide / osc freq
    0xA8, 0x3F,                // Multiplex ratio = 64
    0xD3, 0x00,                // Display offset = 0
    0x40,                     // Display start line = 0
    0x8D, 0x14,                // Charge pump: enable (internal)
    0x20, 0x00,                // Memory addressing mode: horizontal
    0xA1,                     // Segment re-map (column 127 = SEG0)
    0xC8,                     // COM scan direction: remapped
    0xDA, 0x12,                // COM pins hardware config
    0x81, 0xCF,                // Contrast
    0xD9, 0xF1,                // Pre-charge period
    0xDB, 0x40,                // VCOMH deselect level
    0xA4,                     // Entire display follows RAM content (normal)
    0xA6,                     // Normal (not inverted)
    0xAF                      // Display ON
};

// Sets the column/page address range to the full screen before each flush
// (memory addressing mode is horizontal, so after writing all 128 columns
// of a page the controller auto-advances to the next page - matches the
// framebuffer's own page-major layout exactly).
static const uint8_t oledSetAddrCmds[] = {
    0x00,                     // control byte: command stream
    0x21, 0x00, (SSD1306_WIDTH - 1),                // Column address 0-127
    0x22, 0x00, (SSD1306_BUF_PAGES - 1)             // Page address 0..(BUF_PAGES-1) - only the buffered pages
};

// --- Font: digits, uppercase A-Z, space, colon -----------------------------
// 5 columns per glyph (bit0 = top pixel .. bit6 = bottom pixel of a 7-row
// glyph; bit7 unused/0), one blank column of spacing follows each glyph
// when drawn. Reproduced from memory of the classic, widely-used 5x7
// bitmap font - NOT independently verified byte-for-byte against a
// reference. Spot-check against the real display; flag any glyph that
// looks wrong and it can be corrected individually.
typedef struct { char c; uint8_t col[5]; } FONT_GLYPH;

static const FONT_GLYPH SSD1306Font5x7[] = {
    {' ', {0x00, 0x00, 0x00, 0x00, 0x00}},
    {':', {0x00, 0x36, 0x36, 0x00, 0x00}},
    {'0', {0x3E, 0x51, 0x49, 0x45, 0x3E}},
    {'1', {0x00, 0x42, 0x7F, 0x40, 0x00}},
    {'2', {0x42, 0x61, 0x51, 0x49, 0x46}},
    {'3', {0x21, 0x41, 0x45, 0x4B, 0x31}},
    {'4', {0x18, 0x14, 0x12, 0x7F, 0x10}},
    {'5', {0x27, 0x45, 0x45, 0x45, 0x39}},
    {'6', {0x3C, 0x4A, 0x49, 0x49, 0x30}},
    {'7', {0x01, 0x71, 0x09, 0x05, 0x03}},
    {'8', {0x36, 0x49, 0x49, 0x49, 0x36}},
    {'9', {0x06, 0x49, 0x49, 0x29, 0x1E}},
    {'A', {0x7E, 0x11, 0x11, 0x11, 0x7E}},
    {'B', {0x7F, 0x49, 0x49, 0x49, 0x36}},
    {'C', {0x3E, 0x41, 0x41, 0x41, 0x22}},
    {'D', {0x7F, 0x41, 0x41, 0x22, 0x1C}},
    {'E', {0x7F, 0x49, 0x49, 0x49, 0x41}},
    {'F', {0x7F, 0x09, 0x09, 0x09, 0x01}},
    {'G', {0x3E, 0x41, 0x49, 0x49, 0x7A}},
    {'H', {0x7F, 0x08, 0x08, 0x08, 0x7F}},
    {'I', {0x00, 0x41, 0x7F, 0x41, 0x00}},
    {'J', {0x20, 0x40, 0x41, 0x3F, 0x01}},
    {'K', {0x7F, 0x08, 0x14, 0x22, 0x41}},
    {'L', {0x7F, 0x40, 0x40, 0x40, 0x40}},
    {'M', {0x7F, 0x02, 0x0C, 0x02, 0x7F}},
    {'N', {0x7F, 0x04, 0x08, 0x10, 0x7F}},
    {'O', {0x3E, 0x41, 0x41, 0x41, 0x3E}},
    {'P', {0x7F, 0x09, 0x09, 0x09, 0x06}},
    {'Q', {0x3E, 0x41, 0x51, 0x21, 0x5E}},
    {'R', {0x7F, 0x09, 0x19, 0x29, 0x46}},
    {'S', {0x46, 0x49, 0x49, 0x49, 0x31}},
    {'T', {0x01, 0x01, 0x7F, 0x01, 0x01}},
    {'U', {0x3F, 0x40, 0x40, 0x40, 0x3F}},
    {'V', {0x1F, 0x20, 0x40, 0x20, 0x1F}},
    {'W', {0x3F, 0x40, 0x38, 0x40, 0x3F}},
    {'X', {0x63, 0x14, 0x08, 0x14, 0x63}},
    {'Y', {0x07, 0x08, 0x70, 0x08, 0x07}},
    {'Z', {0x61, 0x51, 0x49, 0x45, 0x43}},
};
#define FONT_GLYPH_COUNT (sizeof(SSD1306Font5x7) / sizeof(SSD1306Font5x7[0]))

// --- Drawing -----------------------------------------------------------

void SSD1306_Clear(void)
{
    memset(FB_PIXELS, 0x00, SSD1306_WIDTH * SSD1306_BUF_PAGES);
}

void SSD1306_SetPixel(uint8_t x, uint8_t y, bool on)
{
    uint8_t page, bit;
    uint16_t index;

    // Bound against the buffered area (SSD1306_BUF_PAGES pages), not the
    // full physical SSD1306_HEIGHT - rows below that aren't backed by RAM.
    if (x >= SSD1306_WIDTH || y >= (SSD1306_BUF_PAGES * 8))
    {
        return;
    }

    page  = y >> 3;
    bit   = y & 0x07;
    index = ((uint16_t)page * SSD1306_WIDTH) + x;

    if (on)
    {
        FB_PIXELS[index] |= (uint8_t)(1u << bit);
    }
    else
    {
        FB_PIXELS[index] &= (uint8_t)~(1u << bit);
    }
}

void SSD1306_DrawChar(uint8_t x, uint8_t page, char c)
{
    uint8_t i;
    uint16_t base;
    const FONT_GLYPH *glyph = NULL;

    if (page >= SSD1306_BUF_PAGES || (uint16_t)x + 5 >= SSD1306_WIDTH)
    {
        return;
    }

    for (i = 0; i < FONT_GLYPH_COUNT; i++)
    {
        if (SSD1306Font5x7[i].c == c)
        {
            glyph = &SSD1306Font5x7[i];
            break;
        }
    }
    if (glyph == NULL)
    {
        return;   // Unsupported character - skip silently rather than draw garbage
    }

    base = ((uint16_t)page * SSD1306_WIDTH) + x;
    for (i = 0; i < 5; i++)
    {
        FB_PIXELS[base + i] = glyph->col[i];
    }
    FB_PIXELS[base + 5] = 0x00;   // one blank column of spacing
}

void SSD1306_DrawString(uint8_t x, uint8_t page, const char *str)
{
    while (*str != '\0')
    {
        SSD1306_DrawChar(x, page, *str);
        x = (uint8_t)(x + 6);   // 5 glyph columns + 1 spacing column
        str++;
    }
}

void SSD1306_DrawUInt(uint8_t x, uint8_t page, uint16_t value, uint8_t digitCount)
{
    char buf[6];   // up to 5 digits (0-65535) + NUL
    int8_t i;

    if (digitCount > 5)
    {
        digitCount = 5;
    }
    buf[digitCount] = '\0';
    for (i = (int8_t)digitCount - 1; i >= 0; i--)
    {
        buf[i] = (char)('0' + (value % 10));
        value /= 10;
    }
    SSD1306_DrawString(x, page, buf);
}

void OLED_RequestFlush(void)
{
    oledDirty = true;
}

bool OLED_IsReady(void)
{
    return oledReady;
}

// --- Non-blocking init/flush state machine ----------------------------

typedef enum
{
    OLED_STATE_RESET_ASSERT = 0,
    OLED_STATE_RESET_HOLD,
    OLED_STATE_RESET_RELEASE,
    OLED_STATE_RESET_SETTLE,
    OLED_STATE_INIT_QUEUE,
    OLED_STATE_INIT_WAIT,
    OLED_STATE_IDLE,
    OLED_STATE_FLUSH_ADDR_QUEUE,
    OLED_STATE_FLUSH_ADDR_WAIT,
    OLED_STATE_FLUSH_DATA_QUEUE,
    OLED_STATE_FLUSH_DATA_WAIT
} OLED_STATE;

static OLED_STATE oledState = OLED_STATE_RESET_ASSERT;
static uint8_t     oledTickCounter = 0;

// Arbitrary small tick counts, not tied to any millisecond/SOF timer -
// just "N calls to OLED_Tasks() have gone by". The datasheet only
// requires a few microseconds of RES-low and a short stabilization delay,
// so a handful of main-loop ticks is a comfortably safe margin either way.
#define OLED_RESET_HOLD_TICKS   10
#define OLED_RESET_SETTLE_TICKS 10

void SSD1306_Init(void)
{
    OLED_RES_TRIS = 0;      // RES as output
    OLED_RES_LAT  = 1;      // Idle high until the reset sequence runs

    framebuffer[0] = 0x40;               // fixed "data stream" control byte

    SSD1306_Clear();
    oledDirty = false;
    oledReady = false;
    oledTickCounter = 0;
    oledState = OLED_STATE_RESET_ASSERT;
}

void OLED_Tasks(void)
{
    I2C_Tasks();

    switch (oledState)
    {
        case OLED_STATE_RESET_ASSERT:
            OLED_RES_LAT = 0;           // Assert reset (active low)
            oledTickCounter = 0;
            oledState = OLED_STATE_RESET_HOLD;
            break;

        case OLED_STATE_RESET_HOLD:
            if (++oledTickCounter >= OLED_RESET_HOLD_TICKS)
            {
                oledState = OLED_STATE_RESET_RELEASE;
            }
            break;

        case OLED_STATE_RESET_RELEASE:
            OLED_RES_LAT = 1;           // Release reset
            oledTickCounter = 0;
            oledState = OLED_STATE_RESET_SETTLE;
            break;

        case OLED_STATE_RESET_SETTLE:
            if (++oledTickCounter >= OLED_RESET_SETTLE_TICKS)
            {
                oledState = OLED_STATE_INIT_QUEUE;
            }
            break;

        case OLED_STATE_INIT_QUEUE:
            if (I2C_IsIdle() && I2C_WriteQueue(SSD1306_I2C_ADDR, oledInitCmds, sizeof(oledInitCmds)))
            {
                oledState = OLED_STATE_INIT_WAIT;
            }
            break;

        case OLED_STATE_INIT_WAIT:
            if (I2C_IsIdle())
            {
                oledReady = true;
                oledState = OLED_STATE_IDLE;
            }
            break;

        case OLED_STATE_IDLE:
            if (oledDirty && I2C_IsIdle())
            {
                oledState = OLED_STATE_FLUSH_ADDR_QUEUE;
            }
            break;

        case OLED_STATE_FLUSH_ADDR_QUEUE:
            if (I2C_IsIdle() && I2C_WriteQueue(SSD1306_I2C_ADDR, oledSetAddrCmds, sizeof(oledSetAddrCmds)))
            {
                oledState = OLED_STATE_FLUSH_ADDR_WAIT;
            }
            break;

        case OLED_STATE_FLUSH_ADDR_WAIT:
            if (I2C_IsIdle())
            {
                oledState = OLED_STATE_FLUSH_DATA_QUEUE;
            }
            break;

        case OLED_STATE_FLUSH_DATA_QUEUE:
            if (I2C_IsIdle() && I2C_WriteQueue(SSD1306_I2C_ADDR, framebuffer, sizeof(framebuffer)))
            {
                oledDirty = false;   // Snapshot taken - a new RequestFlush() during
                                      // the transfer will correctly trigger another pass
                oledState = OLED_STATE_FLUSH_DATA_WAIT;
            }
            break;

        case OLED_STATE_FLUSH_DATA_WAIT:
            if (I2C_IsIdle())
            {
                oledState = OLED_STATE_IDLE;
            }
            break;
    }
}

/*******************************************************************************
 End of File
*/
