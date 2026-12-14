/*******************************************************************************
 nRF24L01+ driver - PTX (primary transmitter) role, non-blocking.

 This board is the macro pad's wireless transmitter - a separate receiver
 dongle (its own firmware/hardware, not part of this project) listens on
 the same address/channel and re-presents the data to the PC, the way a
 wireless keyboard's USB dongle does. Building that receiver is a separate
 task - ask if/when you want help with it.

 Wiring: bit-banged SPI (see spi_bitbang.h) - CE=RD1, CSN=RD2, SCK=RD3,
 MOSI=RD4, MISO=RD5. Hardware MSSP isn't available here because it's
 already committed to the OLED's hardware I2C (RB0/RB1) - see spi_bitbang.h
 for why those pins can't also serve the radio.

 Radio config (change here if it doesn't match your receiver - both ends
 must agree):
   Channel:       76 (2.476 GHz - clear of most Wi-Fi 2.4GHz channels)
   Air data rate: 1 Mbps
   CRC:           2 bytes, enabled
   Auto-Ack + Auto-Retransmit: enabled, ARD=750us, ARC=15 retries - a
     dropped keypress should be retried, not silently lost, for something
     meant to feel like a wired keyboard.
   Address (pipe 0 / TX): 5 bytes, {0xE7,0xE7,0xE7,0xE7,0xE7} - the common
     placeholder used in most nRF24 example code/libraries. This is NOT a
     secret or unique ID - just a matching pair of bytes both radios must
     share. Change it (to anything) on both ends together if you want to
     avoid colliding with another nRF24 project nearby.
   Payload: fixed 8 bytes, sent as the exact same bytes as INPUT_REPORT
     (see app_device_custom_hid.h) - matrixState + potValue + reserved -
     so a receiver dongle built around the same struct decodes both the
     wired-USB and wireless paths identically.

 Non-blocking design: NRF24_Tasks() must be called every main-loop tick
 (same as the project's other *_Tasks() functions) and never blocks - init,
 sending a packet, and waiting for the ack/retry result are all broken into
 small steps that each advance by at most one SPI micro-step per call.
*******************************************************************************/

#ifndef NRF24_H
#define NRF24_H

#include <stdint.h>
#include <stdbool.h>

// One-time setup. Call once at startup (e.g. from APP_MacroPadHardwareInit()).
// Does NOT block - starts the ~100ms datasheet power-on wait, then the
// register init sequence, both driven by subsequent NRF24_Tasks() calls.
void NRF24_Init(void);

// Non-blocking - call every main-loop tick, alongside the other *_Tasks().
void NRF24_Tasks(void);

// True once the power-on wait and register init sequence have completed.
bool NRF24_IsReady(void);

// True when no send is in progress and a new one can be queued (also true
// before any packet has ever been sent, once NRF24_IsReady() is true).
bool NRF24_IsIdle(void);

// Queues an 8-byte payload for transmission. Returns false if a previous
// send hasn't finished yet, or the radio isn't ready yet - check
// NRF24_IsReady() && NRF24_IsIdle() first. Non-blocking - the actual
// over-the-air TX (and ack wait / auto-retry) happens across many
// subsequent NRF24_Tasks() calls; payload8 is copied immediately, so it's
// safe to reuse/modify right after this call returns.
bool NRF24_SendPacket(const uint8_t *payload8);

// Result of the most recently completed send (true = a receiver
// acknowledged it; false = MAX_RT, all auto-retries were exhausted with no
// ack). Only meaningful once NRF24_IsIdle() has gone back to true after a
// send - check it once per completed send, not continuously.
bool NRF24_LastSendAcked(void);

#endif //NRF24_H
