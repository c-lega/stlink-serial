/**
 * main.c - USB CDC to serial bridge for ST-Link V2 clone dongles.
 *
 *   Connector pin 1 (RST)  = PB6 -> USART1_TX  (hardware TX)
 *   Connector pin 5 (SWIM) = PB8 -> TIM4_CH3   (software RX, input capture)
 *
 * Host sets the baud rate through the CDC SetLineCoding request; both
 * directions are reconfigured to match.
 */

#include "main.h"

#include <stdbool.h>

#include "dfu_trigger.h"
#include "soft_uart.h"
#include "status_led.h"
#include "uart_tx.h"
#include "usb_device.h"
#include "usbd_cdc_if.h"

/* The USB device handle, so the LED can follow the enumeration state. */
extern USBD_HandleTypeDef hUsbDeviceFS;

/* Baud requested by the host. Updated from the CDC control callback, so it
 * is polled here rather than acted on directly from interrupt context. */
volatile uint32_t g_requested_baud = 115200u;
static uint32_t s_active_baud;

/* Raised by the CDC layer when the host requests firmware update mode. */
volatile bool g_dfu_requested = false;

static void SystemClock_Config(void);
static void Error_Handler_Loop(void);

int main(void)
{
    /*
     * The bootloader hands over with the USB peripheral still enabled and
     * its interrupt unmasked. Left alone it would fire into this image's
     * vector table before MX_USB_DEVICE_Init() has set the stack up.
     * Return the peripherals to reset state first.
     */
    __disable_irq();
    for (uint32_t i = 0u; i < 8u; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }
    RCC->APB1RSTR = 0xFFFFFFFFu;
    RCC->APB1RSTR = 0u;
    RCC->APB2RSTR = 0xFFFFFFFFu;
    RCC->APB2RSTR = 0u;
    __enable_irq();

    HAL_Init();
    SystemClock_Config();

    status_led_init();

    s_active_baud = g_requested_baud;
    uart_tx_init(s_active_baud);
    soft_uart_init(s_active_baud);

    MX_USB_DEVICE_Init();

    for (;;) {
        uint8_t chunk[64];
        uint32_t n = 0u;

        /* Follow the USB state: a configured device means the host has
         * enumerated us and the bridge is usable. Anything else is still
         * coming up, or the cable is in a hub that has not configured us. */
        status_led_set(hUsbDeviceFS.dev_state == USBD_STATE_CONFIGURED
                           ? STATUS_LED_READY
                           : STATUS_LED_IDLE);
        status_led_poll();

        /* Enter the DFU bootloader if the host asked for it. Handled here
         * rather than in the USB interrupt so the control transfer that
         * requested it can complete first. */
        if (g_dfu_requested) {
            /* Let the host see the transfer finish and the device detach
             * cleanly, otherwise some stacks log an error on the reset. */
            HAL_Delay(50);
            dfu_trigger_reboot();
        }

        /* Apply a baud change requested by the host. Done here, in thread
         * context, so the peripherals are not reconfigured underneath a
         * running ISR. */
        if (g_requested_baud != s_active_baud) {
            s_active_baud = g_requested_baud;
            uart_tx_init(s_active_baud);
            soft_uart_init(s_active_baud);
        }

        /* Serial -> USB. Batch into one CDC packet to keep throughput up;
         * a byte-at-a-time transmit would stall at 115200. */
        while (n < sizeof(chunk)) {
            uint8_t b;
            if (!soft_uart_read(&b)) {
                break;
            }
            chunk[n++] = b;
        }

        if (n > 0u) {
            status_led_activity();

            /* Retry while the endpoint is busy. The FIFO keeps absorbing
             * incoming bytes in the meantime. */
            while (CDC_Transmit_FS(chunk, (uint16_t)n) == USBD_BUSY) {
                /* Keep the pattern advancing: this spin can last several
                 * milliseconds if the host is slow to drain the endpoint,
                 * and a frozen LED would look like a hang. */
                status_led_poll();
            }
        }

        /* USB -> serial is pushed from CDC_Receive_FS into the TX FIFO,
         * so there is nothing to do for that direction here. */
    }
}

/**
 * 72 MHz from the 8 MHz HSE crystal fitted on the clone, with the 48 MHz
 * USB clock derived as PLL/1.5. USB will not enumerate without exactly
 * 48 MHz, so this configuration is not optional.
 */
static void SystemClock_Config(void)
{
    RCC_OscInitTypeDef osc = {0};
    RCC_ClkInitTypeDef clk = {0};
    RCC_PeriphCLKInitTypeDef periph = {0};

    osc.OscillatorType = RCC_OSCILLATORTYPE_HSE;
    osc.HSEState = RCC_HSE_ON;
    osc.HSEPredivValue = RCC_HSE_PREDIV_DIV1;
    osc.PLL.PLLState = RCC_PLL_ON;
    osc.PLL.PLLSource = RCC_PLLSOURCE_HSE;
    osc.PLL.PLLMUL = RCC_PLL_MUL9; /* 8 MHz * 9 = 72 MHz */
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        Error_Handler_Loop();
    }

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                    RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;  /* HCLK  = 72 MHz */
    clk.APB1CLKDivider = RCC_HCLK_DIV2;   /* PCLK1 = 36 MHz, TIM4 = 72 MHz */
    clk.APB2CLKDivider = RCC_HCLK_DIV1;   /* PCLK2 = 72 MHz, USART1 = 72 MHz */
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2) != HAL_OK) {
        Error_Handler_Loop();
    }

    periph.PeriphClockSelection = RCC_PERIPHCLK_USB;
    periph.UsbClockSelection = RCC_USBCLKSOURCE_PLL_DIV1_5; /* 72/1.5 = 48 */
    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        Error_Handler_Loop();
    }
}

/**
 * Fatal error. Blink the LED fast and forever, so a failure at start-up is
 * visible rather than looking like a dead board.
 *
 * Interrupts are left enabled only long enough for SysTick to keep
 * HAL_GetTick() moving; everything else has already failed by this point.
 */
static void Error_Handler_Loop(void)
{
    status_led_init();
    status_led_set(STATUS_LED_ERROR);

    for (;;) {
        status_led_poll();
    }
}

void Error_Handler(void)
{
    Error_Handler_Loop();
}

void HAL_MspInit(void)
{
    __HAL_RCC_AFIO_CLK_ENABLE();
    __HAL_RCC_PWR_CLK_ENABLE();

    /* Free the JTAG pins but keep SWD, so the board stays reprogrammable
     * over SWD after this firmware is flashed. Without this, PB4 and PB3
     * remain JTAG and the debug port behaves inconsistently. */
    __HAL_AFIO_REMAP_SWJ_NOJTAG();
}

void SysTick_Handler(void)
{
    HAL_IncTick();
}

void NMI_Handler(void) {}
void HardFault_Handler(void) { for (;;) {} }
void MemManage_Handler(void) { for (;;) {} }
void BusFault_Handler(void) { for (;;) {} }
void UsageFault_Handler(void) { for (;;) {} }
void SVC_Handler(void) {}
void DebugMon_Handler(void) {}
void PendSV_Handler(void) {}
