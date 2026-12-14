/*******************************************************************************
 Bit-banged SPI Mode 0 master, non-blocking. See spi_bitbang.h.
*******************************************************************************/

#include <xc.h>
#include "spi_bitbang.h"

#define SPI_SCK_TRIS  TRISDbits.TRISD3
#define SPI_SCK_LAT   LATDbits.LATD3
#define SPI_MOSI_TRIS TRISDbits.TRISD4
#define SPI_MOSI_LAT  LATDbits.LATD4
#define SPI_MISO_TRIS TRISDbits.TRISD5
#define SPI_MISO_PORT PORTDbits.RD5

typedef enum
{
    SPI_STATE_IDLE = 0,
    SPI_STATE_BIT_RISE,   // set up MOSI, raise SCK, sample MISO (CPHA=0 leading edge)
    SPI_STATE_BIT_FALL    // lower SCK, advance to the next bit/byte
} SPI_ENGINE_STATE;

static SPI_ENGINE_STATE spiState = SPI_STATE_IDLE;
static const uint8_t   *spiTxData;
static uint8_t          *spiRxData;
static uint8_t           spiLen;
static uint8_t           spiByteIndex;
static uint8_t           spiBitIndex;   // 7..0, MSB first
static uint8_t           spiShiftIn;

void SPI_Init(void)
{
    SPI_SCK_TRIS  = 0;
    SPI_SCK_LAT   = 0;   // Idle low (CPOL = 0)
    SPI_MOSI_TRIS = 0;
    SPI_MOSI_LAT  = 0;
    SPI_MISO_TRIS = 1;

    spiState = SPI_STATE_IDLE;
}

bool SPI_IsIdle(void)
{
    return (spiState == SPI_STATE_IDLE);
}

bool SPI_TransferQueue(const uint8_t *txData, uint8_t *rxData, uint8_t len)
{
    if (spiState != SPI_STATE_IDLE || len == 0)
    {
        return false;
    }

    spiTxData    = txData;
    spiRxData    = rxData;
    spiLen       = len;
    spiByteIndex = 0;
    spiBitIndex  = 7;
    spiShiftIn   = 0;
    spiState     = SPI_STATE_BIT_RISE;
    return true;
}

void SPI_Tasks(void)
{
    switch (spiState)
    {
        case SPI_STATE_IDLE:
            break;

        case SPI_STATE_BIT_RISE:
            SPI_MOSI_LAT = (uint8_t)((spiTxData[spiByteIndex] & (1u << spiBitIndex)) != 0);
            SPI_SCK_LAT  = 1;   // Rising edge - CPHA=0 samples MISO here
            spiShiftIn   = (uint8_t)((spiShiftIn << 1) | (SPI_MISO_PORT ? 1u : 0u));
            spiState     = SPI_STATE_BIT_FALL;
            break;

        case SPI_STATE_BIT_FALL:
            SPI_SCK_LAT = 0;   // Falling edge - MOSI for the next bit is set up after this

            if (spiBitIndex == 0)
            {
                if (spiRxData != NULL)
                {
                    spiRxData[spiByteIndex] = spiShiftIn;
                }
                spiShiftIn = 0;
                spiByteIndex++;

                if (spiByteIndex >= spiLen)
                {
                    spiState = SPI_STATE_IDLE;
                    break;
                }
                spiBitIndex = 7;
            }
            else
            {
                spiBitIndex--;
            }
            spiState = SPI_STATE_BIT_RISE;
            break;
    }
}

/*******************************************************************************
 End of File
*/
