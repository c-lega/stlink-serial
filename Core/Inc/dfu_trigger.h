/**
 * dfu_trigger.h - Application-side entry into the DFU bootloader.
 *
 * Lets the host put the dongle into firmware-update mode over USB alone,
 * with no jumper and no SWD wiring.
 */

#ifndef DFU_TRIGGER_H
#define DFU_TRIGGER_H

#include <stdbool.h>
#include <stdint.h>

/**
 * Set the handshake magic and reset into the bootloader. Does not return.
 */
void dfu_trigger_reboot(void) __attribute__((noreturn));

/**
 * Feed the host's requested baud rate to the 1200-baud touch detector.
 * Returns true if the host asked for the magic rate, meaning the caller
 * should reboot into DFU.
 */
bool dfu_trigger_check_baud(uint32_t baud);

/**
 * Feed received serial bytes to the in-band escape-sequence detector.
 * Returns true once the full sequence has been seen.
 */
bool dfu_trigger_check_bytes(const uint8_t *data, uint32_t len);

#endif /* DFU_TRIGGER_H */
