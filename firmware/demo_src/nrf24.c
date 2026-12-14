/*******************************************************************************
 nRF24L01+ driver (PTX role), non-blocking. See nrf24.h.
*******************************************************************************/

#include <xc.h>
#include <string.h>
#include "nrf24.h"
#include "spi_bitbang.h"

// --- CE / CSN pins ----------------------------------------------------------
#define NRF_CE_TRIS  TRISDbits.TRISD1
#define NRF_CE_LAT   LATDbits.LATD1
#define NRF_CSN_TRIS TRISDbits.TRISD2
#define NRF_CSN_LAT  LATDbits.LATD2

// --- SPI commands ------------------------------------------------------------
#define NRF24_CMD_R_REGISTER   0x00   // OR with a register address, bits 4:0
#define NRF24_CMD_W_REGISTER   0x20   // OR with a register address, bits 4:0
#define NRF24_CMD_W_TX_PAYLOAD 0xA0
#define NRF24_CMD_FLUSH_TX     0xE1
#define NRF24_CMD_FLUSH_RX     0xE2
#define NRF24_CMD_NOP          0xFF   // Also returns STATUS in the first byte back

// --- Registers used ----------------------------------------------------------
#define NRF24_REG_CONFIG      0x00
#define NRF24_REG_EN_AA       0x01
#define NRF24_REG_EN_RXADDR   0x02
#define NRF24_REG_SETUP_AW    0x03
#define NRF24_REG_SETUP_RETR  0x04
#define NRF24_REG_RF_CH       0x05
#define NRF24_REG_RF_SETUP    0x06
#define NRF24_REG_STATUS      0x07
#define NRF24_REG_RX_ADDR_P0  0x0A
#define NRF24_REG_TX_ADDR     0x10
#define NRF24_REG_RX_PW_P0    0x11

#define NRF24_STATUS_TX_DS  0x20
#define NRF24_STATUS_MAX_RT 0x10

// --- Register init table -----------------------------------------------------
// Each entry is one full SPI transaction (CSN framed around it): a command/
// register byte, followed by 0-5 data bytes. Walked once, in order, by
// NRF24_Tasks() during init - see the header comment for what each setting
// means (channel, data rate, auto-ack/retry, address, payload width).
typedef struct
{
    uint8_t cmd;
    uint8_t data[5];
    uint8_t dataLen;
} NRF24_INIT_STEP;

static const NRF24_INIT_STEP nrf24InitSteps[] = {
    { (NRF24_CMD_W_REGISTER | NRF24_REG_CONFIG),     {0x0E, 0, 0, 0, 0}, 1 },  // PWR_UP, CRC 2-byte, PRIM_RX=0 (TX)
    { (NRF24_CMD_W_REGISTER | NRF24_REG_EN_AA),      {0x01, 0, 0, 0, 0}, 1 },  // Auto-ack on pipe 0
    { (NRF24_CMD_W_REGISTER | NRF24_REG_EN_RXADDR),  {0x01, 0, 0, 0, 0}, 1 },  // Pipe 0 RX enabled (needed to receive the ack)
    { (NRF24_CMD_W_REGISTER | NRF24_REG_SETUP_AW),   {0x03, 0, 0, 0, 0}, 1 },  // 5-byte addresses
    { (NRF24_CMD_W_REGISTER | NRF24_REG_SETUP_RETR), {0x2F, 0, 0, 0, 0}, 1 },  // ARD=750us, ARC=15 retries
    { (NRF24_CMD_W_REGISTER | NRF24_REG_RF_CH),      {0x4C, 0, 0, 0, 0}, 1 },  // Channel 76
    { (NRF24_CMD_W_REGISTER | NRF24_REG_RF_SETUP),   {0x06, 0, 0, 0, 0}, 1 },  // 1 Mbps, 0 dBm
    { (NRF24_CMD_W_REGISTER | NRF24_REG_RX_ADDR_P0), {0xE7, 0xE7, 0xE7, 0xE7, 0xE7}, 5 },
    { (NRF24_CMD_W_REGISTER | NRF24_REG_TX_ADDR),    {0xE7, 0xE7, 0xE7, 0xE7, 0xE7}, 5 },
    { (NRF24_CMD_W_REGISTER | NRF24_REG_RX_PW_P0),   {0x08, 0, 0, 0, 0}, 1 },  // 8-byte payload
    { (NRF24_CMD_W_REGISTER | NRF24_REG_STATUS),     {0x70, 0, 0, 0, 0}, 1 },  // Clear any stale IRQ flags
    { NRF24_CMD_FLUSH_TX,                            {0, 0, 0, 0, 0},    0 },
    { NRF24_CMD_FLUSH_RX,                            {0, 0, 0, 0, 0},    0 },
};
#define NRF24_INIT_STEP_COUNT (sizeof(nrf24InitSteps) / sizeof(nrf24InitSteps[0]))

// --- State machine ------------------------------------------------------------
typedef enum
{
    NRF24_STATE_POWERON_WAIT = 0,
    NRF24_STATE_INIT_STEP_BEGIN,
    NRF24_STATE_INIT_STEP_SPI_WAIT,
    NRF24_STATE_IDLE,
    NRF24_STATE_SEND_PAYLOAD_BEGIN,
    NRF24_STATE_SEND_PAYLOAD_SPI_WAIT,
    NRF24_STATE_SEND_CE_PULSE_HIGH,
    NRF24_STATE_SEND_WAIT_TXDONE_BEGIN,
    NRF24_STATE_SEND_WAIT_TXDONE_SPI_WAIT,
    NRF24_STATE_SEND_CLEAR_STATUS_BEGIN,
    NRF24_STATE_SEND_CLEAR_STATUS_SPI_WAIT,
    NRF24_STATE_SEND_FLUSH_TX_BEGIN,
    NRF24_STATE_SEND_FLUSH_TX_SPI_WAIT
} NRF24_STATE;

static NRF24_STATE nrfState = NRF24_STATE_POWERON_WAIT;
static uint8_t      nrfInitStepIndex = 0;
static bool         nrfReady = false;
static bool         nrfLastAcked = false;
static uint8_t      nrfCeTickCounter = 0;

static uint8_t nrfTxBuf[9];   // command byte + up to 8 data bytes (max: TX payload)
static uint8_t nrfRxBuf[9];

// Timer0: 16-bit, internal Fosc/4 clock, 1:256 prescaler -> one tick =
// 256 / (48MHz/4) = 21.33us. Used ONLY as a one-shot "has ~100ms passed
// since reset" poll for the nRF24's datasheet power-on wait - read once,
// non-blocking, never drives an interrupt. This is NOT the SOF-tick
// pattern that was found unreliable elsewhere on this project (that was
// specifically about USB Start-of-Frame timing in Proteus VSM); Timer0 is
// a plain hardware counter with no such history here.
#define NRF24_POWERON_TICKS 4688   // ~100ms
// Generous margin over the datasheet's 10us minimum CE-high pulse to
// trigger a transmission - same "N main-loop ticks, not a calibrated
// timer" approach used for the OLED's RES reset pulse.
#define NRF24_CE_PULSE_TICKS 5

static uint16_t NRF24_ReadTimer0(void)
{
    uint8_t lo = TMR0L;   // Must read low byte first - latches TMR0H for a
    uint8_t hi = TMR0H;   // consistent 16-bit snapshot (PIC18 Timer0 quirk).
    return ((uint16_t)hi << 8) | lo;
}

void NRF24_Init(void)
{
    NRF_CE_TRIS  = 0;
    NRF_CE_LAT   = 0;    // Standby - not transmitting
    NRF_CSN_TRIS = 0;
    NRF_CSN_LAT  = 1;    // Deselected (active low)

    SPI_Init();

    T0CON = 0x87;   // TMR0ON=1, 16-bit, Fosc/4, prescaler 1:256
    TMR0H = 0x00;
    TMR0L = 0x00;

    nrfInitStepIndex = 0;
    nrfReady         = false;
    nrfLastAcked     = false;
    nrfCeTickCounter = 0;
    nrfState         = NRF24_STATE_POWERON_WAIT;
}

bool NRF24_IsReady(void)
{
    return nrfReady;
}

bool NRF24_IsIdle(void)
{
    return (nrfState == NRF24_STATE_IDLE);
}

bool NRF24_LastSendAcked(void)
{
    return nrfLastAcked;
}

bool NRF24_SendPacket(const uint8_t *payload8)
{
    if (!nrfReady || nrfState != NRF24_STATE_IDLE)
    {
        return false;
    }

    nrfTxBuf[0] = NRF24_CMD_W_TX_PAYLOAD;
    memcpy(&nrfTxBuf[1], payload8, 8);
    nrfState = NRF24_STATE_SEND_PAYLOAD_BEGIN;
    return true;
}

void NRF24_Tasks(void)
{
    SPI_Tasks();

    switch (nrfState)
    {
        case NRF24_STATE_POWERON_WAIT:
            if (NRF24_ReadTimer0() >= NRF24_POWERON_TICKS)
            {
                nrfInitStepIndex = 0;
                nrfState = NRF24_STATE_INIT_STEP_BEGIN;
            }
            break;

        case NRF24_STATE_INIT_STEP_BEGIN:
            if (nrfInitStepIndex >= NRF24_INIT_STEP_COUNT)
            {
                nrfReady = true;
                nrfState = NRF24_STATE_IDLE;
                break;
            }
            if (SPI_IsIdle())
            {
                const NRF24_INIT_STEP *step = &nrf24InitSteps[nrfInitStepIndex];
                uint8_t len = (uint8_t)(1 + step->dataLen);

                nrfTxBuf[0] = step->cmd;
                memcpy(&nrfTxBuf[1], step->data, step->dataLen);

                NRF_CSN_LAT = 0;
                SPI_TransferQueue(nrfTxBuf, NULL, len);
                nrfState = NRF24_STATE_INIT_STEP_SPI_WAIT;
            }
            break;

        case NRF24_STATE_INIT_STEP_SPI_WAIT:
            if (SPI_IsIdle())
            {
                NRF_CSN_LAT = 1;
                nrfInitStepIndex++;
                nrfState = NRF24_STATE_INIT_STEP_BEGIN;
            }
            break;

        case NRF24_STATE_IDLE:
            break;   // Waiting for NRF24_SendPacket()

        case NRF24_STATE_SEND_PAYLOAD_BEGIN:
            if (SPI_IsIdle())
            {
                // nrfTxBuf[0..8] (cmd + 8 payload bytes) already loaded by
                // NRF24_SendPacket().
                NRF_CSN_LAT = 0;
                SPI_TransferQueue(nrfTxBuf, NULL, 9);
                nrfState = NRF24_STATE_SEND_PAYLOAD_SPI_WAIT;
            }
            break;

        case NRF24_STATE_SEND_PAYLOAD_SPI_WAIT:
            if (SPI_IsIdle())
            {
                NRF_CSN_LAT = 1;
                NRF_CE_LAT  = 1;   // Start the transmission
                nrfCeTickCounter = 0;
                nrfState = NRF24_STATE_SEND_CE_PULSE_HIGH;
            }
            break;

        case NRF24_STATE_SEND_CE_PULSE_HIGH:
            if (++nrfCeTickCounter >= NRF24_CE_PULSE_TICKS)
            {
                NRF_CE_LAT = 0;
                nrfState = NRF24_STATE_SEND_WAIT_TXDONE_BEGIN;
            }
            break;

        case NRF24_STATE_SEND_WAIT_TXDONE_BEGIN:
            // Poll STATUS (via NOP, which always shifts STATUS back in the
            // first byte) until TX_DS (acked) or MAX_RT (retries exhausted).
            if (SPI_IsIdle())
            {
                nrfTxBuf[0] = NRF24_CMD_NOP;
                NRF_CSN_LAT = 0;
                SPI_TransferQueue(nrfTxBuf, nrfRxBuf, 1);
                nrfState = NRF24_STATE_SEND_WAIT_TXDONE_SPI_WAIT;
            }
            break;

        case NRF24_STATE_SEND_WAIT_TXDONE_SPI_WAIT:
            if (SPI_IsIdle())
            {
                NRF_CSN_LAT = 1;

                if ((nrfRxBuf[0] & (NRF24_STATUS_TX_DS | NRF24_STATUS_MAX_RT)) != 0)
                {
                    nrfLastAcked = ((nrfRxBuf[0] & NRF24_STATUS_TX_DS) != 0);
                    nrfState = NRF24_STATE_SEND_CLEAR_STATUS_BEGIN;
                }
                else
                {
                    nrfState = NRF24_STATE_SEND_WAIT_TXDONE_BEGIN;   // Keep polling
                }
            }
            break;

        case NRF24_STATE_SEND_CLEAR_STATUS_BEGIN:
            if (SPI_IsIdle())
            {
                nrfTxBuf[0] = (NRF24_CMD_W_REGISTER | NRF24_REG_STATUS);
                nrfTxBuf[1] = (NRF24_STATUS_TX_DS | NRF24_STATUS_MAX_RT);   // Write-1-to-clear
                NRF_CSN_LAT = 0;
                SPI_TransferQueue(nrfTxBuf, NULL, 2);
                nrfState = NRF24_STATE_SEND_CLEAR_STATUS_SPI_WAIT;
            }
            break;

        case NRF24_STATE_SEND_CLEAR_STATUS_SPI_WAIT:
            if (SPI_IsIdle())
            {
                NRF_CSN_LAT = 1;

                if (!nrfLastAcked)
                {
                    // MAX_RT: the failed payload stays stuck in the TX FIFO
                    // until flushed, per the datasheet.
                    nrfState = NRF24_STATE_SEND_FLUSH_TX_BEGIN;
                }
                else
                {
                    nrfState = NRF24_STATE_IDLE;
                }
            }
            break;

        case NRF24_STATE_SEND_FLUSH_TX_BEGIN:
            if (SPI_IsIdle())
            {
                nrfTxBuf[0] = NRF24_CMD_FLUSH_TX;
                NRF_CSN_LAT = 0;
                SPI_TransferQueue(nrfTxBuf, NULL, 1);
                nrfState = NRF24_STATE_SEND_FLUSH_TX_SPI_WAIT;
            }
            break;

        case NRF24_STATE_SEND_FLUSH_TX_SPI_WAIT:
            if (SPI_IsIdle())
            {
                NRF_CSN_LAT = 1;
                nrfState = NRF24_STATE_IDLE;
            }
            break;
    }
}

/*******************************************************************************
 End of File
*/
