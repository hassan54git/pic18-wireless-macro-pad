/*******************************************************************************
 Non-blocking I2C Master driver (PIC18F4550 hardware MSSP module).

 SDA = RB0, SCL = RB1 - the PIC18F4550's only hardware I2C pins (see the
 project notes: these had to be freed up from the matrix, which moved to
 RC0/RC1).

 Design: a single queued "transaction" (7-bit address + a data buffer +
 length, write-only - nothing on this board needs to read from I2C).
 I2C_Tasks() advances that transaction by at most one MSSP micro-step per
 call (Start, address byte, one data byte, Stop) and never spin-waits -
 same non-blocking philosophy as the matrix scan / ADC state machines in
 app_device_custom_hid.c. A multi-hundred-byte transaction (e.g. flushing
 the OLED framebuffer) is entirely valid to leave "open" across many
 non-blocking main-loop ticks - the I2C bus just idles with SCL held
 until the next byte is clocked out, which is legal I2C behavior (this is
 effectively master-side clock stretching).
*******************************************************************************/

#ifndef I2C_H
#define I2C_H

#include <stdint.h>
#include <stdbool.h>

// One-time MSSP hardware setup. Call once at power-up.
void I2C_Init(void);

// Queues a write-only transaction: START, address+W, len data bytes, STOP.
// data must remain valid until the transaction completes (I2C_IsIdle()
// becomes true again) - the buffer is NOT copied.
// Returns false (and queues nothing) if a transaction is already in
// progress, or if len == 0. Caller should retry on a later tick.
bool I2C_WriteQueue(uint8_t address7bit, const uint8_t *data, uint16_t len);

// Non-blocking: advances the current transaction by at most one MSSP
// operation. Call every main-loop tick. Never blocks.
void I2C_Tasks(void);

// True once the engine has finished the queued transaction (or has none
// queued) and is ready to accept a new I2C_WriteQueue() call.
bool I2C_IsIdle(void);

#endif //I2C_H
