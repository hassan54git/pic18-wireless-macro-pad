/*******************************************************************************
 Generic non-blocking bit-banged SPI Mode 0 (CPOL=0, CPHA=0) master.

 Pins: SCK=RD3, MOSI=RD4, MISO=RD5 (see nrf24.h for why this is bit-banged
 rather than using the PIC18F4550's hardware MSSP module - short version:
 MSSP is already committed to hardware I2C for the OLED (i2c.h), and I2C/
 SPI share the same physical pins - SCL/SDA double as SCK/SDI - on this
 chip's single MSSP module. Those pins are already wired point-to-point to
 the OLED, not on a shared bus, so they can't also reach the nRF24L01+.

 Non-blocking design: SPI_Tasks() advances by exactly one clock edge per
 call (two calls per bit, so ~16 calls per byte) - never spin-waits, safe
 to call every main-loop tick alongside the project's other *_Tasks()
 functions (MATRIX_ScanTasks(), ADC_PotTasks(), I2C_Tasks(), OLED_Tasks()).
*******************************************************************************/

#ifndef SPI_BITBANG_H
#define SPI_BITBANG_H

#include <stdint.h>
#include <stdbool.h>

// One-time setup: configures SCK/MOSI as outputs (idle low), MISO as input.
void SPI_Init(void);

// True when no transfer is in progress and a new one can be queued.
bool SPI_IsIdle(void);

// Queues a full-duplex transfer, MSB-first, byte 0 first. txData must stay
// valid for the whole transfer (this driver does not copy it - it reads
// straight from the pointer across many SPI_Tasks() calls). Pass
// rxData = NULL to discard received bytes (they're still clocked/sampled
// either way - SPI is inherently full-duplex, there's no way to clock only
// one direction). Returns false if a transfer is already in progress, or
// len == 0.
bool SPI_TransferQueue(const uint8_t *txData, uint8_t *rxData, uint8_t len);

// Non-blocking - call every main-loop tick.
void SPI_Tasks(void);

#endif //SPI_BITBANG_H
