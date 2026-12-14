/*******************************************************************************
 Non-blocking I2C Master driver (PIC18F4550 hardware MSSP module).
 See i2c.h for the design rationale.
*******************************************************************************/

#include <xc.h>
#include "i2c.h"

typedef enum
{
    I2C_STATE_IDLE = 0,
    I2C_STATE_START,
    I2C_STATE_START_WAIT,
    I2C_STATE_ADDRESS_WAIT,
    I2C_STATE_DATA,
    I2C_STATE_DATA_WAIT,
    I2C_STATE_STOP,
    I2C_STATE_STOP_WAIT
} I2C_STATE;

static I2C_STATE       i2cState = I2C_STATE_IDLE;
static uint8_t          i2cAddressByte;
static const uint8_t   *i2cData;
static uint16_t         i2cLen;
static uint16_t         i2cIndex;

void I2C_Init(void)
{
    // The MSSP module drives SDA/SCL open-drain in I2C mode; TRIS is left
    // as input (1) on both - the module pulls a line low when needed and
    // otherwise lets it float, external/onboard pull-ups bring it back
    // high. This is the standard PIC18F I2C master TRIS setup.
    TRISBbits.TRISB0 = 1;   // SDA
    TRISBbits.TRISB1 = 1;   // SCL

    SSPSTATbits.SMP = 1;    // Standard-speed slew rate control (100kHz)
    SSPSTATbits.CKE = 0;    // SMBus levels disabled

    SSPCON1 = 0b00101000;   // SSPEN=1, SSPM3:0=1000 -> I2C Master mode
    SSPCON2 = 0x00;

    // Baud rate generator: SCL = Fosc / (4 * (SSPADD+1)).
    // At Fosc=48MHz, SSPADD=119 -> 100kHz (I2C Standard mode). Chosen
    // deliberately conservative (not 400kHz Fast mode) for the same
    // reason other peripherals on this board were tuned conservatively -
    // maximize the odds of matching Proteus VSM's simulation behavior on
    // the first pass rather than chasing a speed this project doesn't need.
    SSPADD = 119;

    PIR1bits.SSPIF = 0;
    i2cState = I2C_STATE_IDLE;
}

bool I2C_IsIdle(void)
{
    return (i2cState == I2C_STATE_IDLE);
}

bool I2C_WriteQueue(uint8_t address7bit, const uint8_t *data, uint16_t len)
{
    if (i2cState != I2C_STATE_IDLE || len == 0)
    {
        return false;
    }

    i2cAddressByte = (uint8_t)(address7bit << 1);   // R/W = 0 (write)
    i2cData        = data;
    i2cLen         = len;
    i2cIndex       = 0;
    i2cState       = I2C_STATE_START;
    return true;
}

void I2C_Tasks(void)
{
    switch (i2cState)
    {
        case I2C_STATE_IDLE:
            break;

        case I2C_STATE_START:
            PIR1bits.SSPIF = 0;
            SSPCON2bits.SEN = 1;        // Initiate Start condition
            i2cState = I2C_STATE_START_WAIT;
            break;

        case I2C_STATE_START_WAIT:
            if (PIR1bits.SSPIF)
            {
                PIR1bits.SSPIF = 0;
                SSPBUF = i2cAddressByte;
                i2cState = I2C_STATE_ADDRESS_WAIT;
            }
            break;

        case I2C_STATE_ADDRESS_WAIT:
            if (PIR1bits.SSPIF)
            {
                PIR1bits.SSPIF = 0;
                if (SSPCON2bits.ACKSTAT)     // NACK - no device answered
                {
                    i2cState = I2C_STATE_STOP;   // Abort cleanly, still issue STOP
                }
                else
                {
                    i2cState = I2C_STATE_DATA;
                }
            }
            break;

        case I2C_STATE_DATA:
            if (i2cIndex < i2cLen)
            {
                SSPBUF = i2cData[i2cIndex++];
                i2cState = I2C_STATE_DATA_WAIT;
            }
            else
            {
                i2cState = I2C_STATE_STOP;
            }
            break;

        case I2C_STATE_DATA_WAIT:
            if (PIR1bits.SSPIF)
            {
                PIR1bits.SSPIF = 0;
                // A mid-stream NACK isn't handled specially - the
                // transaction just runs to completion anyway rather than
                // stalling the state machine indefinitely.
                i2cState = I2C_STATE_DATA;
            }
            break;

        case I2C_STATE_STOP:
            PIR1bits.SSPIF = 0;
            SSPCON2bits.PEN = 1;        // Initiate Stop condition
            i2cState = I2C_STATE_STOP_WAIT;
            break;

        case I2C_STATE_STOP_WAIT:
            if (PIR1bits.SSPIF)
            {
                PIR1bits.SSPIF = 0;
                i2cState = I2C_STATE_IDLE;
            }
            break;
    }
}

/*******************************************************************************
 End of File
*/
