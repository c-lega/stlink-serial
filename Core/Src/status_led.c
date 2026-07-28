/**
 * status_led.c - Status indication on the dongle's built-in LED.
 *
 * PA9 is USART1_TX in the default pin mapping, so this only works because
 * USART1 is remapped to PB6/PB7 (see uart_tx.c). With the remap in place
 * AFIO releases PA9 and it is available as an ordinary output.
 *
 * Patterns are driven from HAL_GetTick() and evaluated by polling, so
 * nothing here blocks and no extra timer is consumed.
 */

#include "status_led.h"

#include "stm32f1xx_hal.h"

#define LED_PORT GPIOA
#define LED_PIN  GPIO_PIN_9

/* The LED is wired to light when the pin is driven high. */
#define LED_ACTIVE_STATE GPIO_PIN_SET

/* Pattern timings in milliseconds. */
#define IDLE_PERIOD_MS     1500u  /* slow heartbeat while unconnected   */
#define IDLE_ON_MS           60u  /* short flash, so idle looks distinct */
#define ERROR_PERIOD_MS     200u  /* fast, obviously wrong               */
#define TRAFFIC_BLINK_MS     40u  /* visible flicker per burst of bytes  */
#define TRAFFIC_IDLE_MS     150u  /* fall back to steady after this gap  */

static volatile status_led_state_t s_state = STATUS_LED_IDLE;

/* Set by status_led_activity(), consumed by the poll. volatile because the
 * USB and timer interrupts both raise it. */
static volatile uint8_t s_activity;

static uint32_t s_phase_start;
static uint32_t s_last_activity;
static uint8_t  s_lit;

static void led_write(uint8_t on)
{
    /* Track the current state so the GPIO is only touched on a change. */
    if (on == s_lit) {
        return;
    }
    s_lit = on;

    HAL_GPIO_WritePin(LED_PORT, LED_PIN,
                      on ? LED_ACTIVE_STATE
                         : (GPIO_PinState)!LED_ACTIVE_STATE);
}

void status_led_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_GPIOA_CLK_ENABLE();

    gpio.Pin = LED_PIN;
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(LED_PORT, &gpio);

    /* Force the first led_write() to actually drive the pin. */
    s_lit = 0xFFu;
    led_write(0u);

    s_phase_start = HAL_GetTick();
    s_last_activity = 0u;
}

void status_led_set(status_led_state_t state)
{
    if (state != s_state) {
        s_state = state;
        s_phase_start = HAL_GetTick();
    }
}

void status_led_activity(void)
{
    s_activity = 1u;
}

void status_led_poll(void)
{
    uint32_t now = HAL_GetTick();
    uint32_t elapsed = now - s_phase_start;

    if (s_activity) {
        s_activity = 0u;
        s_last_activity = now;
    }

    switch (s_state) {
    case STATUS_LED_READY:
    case STATUS_LED_TRAFFIC:
        /*
         * Steady on when the link is up. Traffic inverts the LED in short
         * blinks, which reads as a flicker against the steady state and is
         * far easier to see than blinking up from off.
         */
        if ((now - s_last_activity) < TRAFFIC_IDLE_MS) {
            led_write(((now / TRAFFIC_BLINK_MS) & 1u) == 0u);
        } else {
            led_write(1u);
        }
        break;

    case STATUS_LED_ERROR:
        led_write((elapsed % ERROR_PERIOD_MS) < (ERROR_PERIOD_MS / 2u));
        break;

    case STATUS_LED_IDLE:
    default:
        /* Brief flash on a long period: clearly alive, clearly not ready. */
        led_write((elapsed % IDLE_PERIOD_MS) < IDLE_ON_MS);
        break;
    }
}
