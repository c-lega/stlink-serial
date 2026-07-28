/**
 * status_led.h - Status indication on the dongle's built-in LED.
 *
 * The clone has one LED on PA9, driven by a single GPIO (confirmed against
 * the Black Magic Debug stlink platform, which drives exactly one pin and
 * selects PA9 for ST-Link V2 hardware). The part is a bicolour red/blue
 * type, but both colours sit across the same two nodes, so the colour is
 * fixed by the wiring and cannot be chosen in software. State is therefore
 * conveyed by blink pattern rather than by colour.
 *
 * If a second, independently driven LED pin is ever identified on a given
 * board, define STATUS_LED_SECOND_PORT/PIN and the module will drive it as
 * a distinct colour without any other change.
 */

#ifndef STATUS_LED_H
#define STATUS_LED_H

#include <stdint.h>

typedef enum {
    /* Enumerating, or host has not opened the port. Slow heartbeat. */
    STATUS_LED_IDLE = 0,
    /* Port open, link up, no traffic. Steady on. */
    STATUS_LED_READY,
    /* Bytes moving. Flickers with traffic. */
    STATUS_LED_TRAFFIC,
    /* Something is wrong and the bridge is not usable. Fast panic blink. */
    STATUS_LED_ERROR,
} status_led_state_t;

/** Configure the LED GPIO. Call once after the clocks are up. */
void status_led_init(void);

/** Select the pattern to display. Cheap; safe to call every loop. */
void status_led_set(status_led_state_t state);

/**
 * Note that data moved, so the traffic pattern has something to show.
 * Safe from interrupt context.
 */
void status_led_activity(void);

/**
 * Advance the pattern. Call frequently from the main loop; it uses
 * HAL_GetTick() internally and never blocks.
 */
void status_led_poll(void);

#endif /* STATUS_LED_H */
