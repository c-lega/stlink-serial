/**
 * Bootloader main.c - USB DFU bootloader for the ST-Link clone dongle.
 *
 * Decides between running the application and entering DFU mode, then does
 * one or the other. Never returns.
 *
 * DFU is entered when any of these holds:
 *   1. The application asked for it (magic word in RAM, set before reset).
 *   2. Connector pin 6 (SWDIO) is jumpered to GND at power-up.
 *   3. No valid application is present.
 *
 * Otherwise control passes to the application at 0x08004000.
 */

#include "main.h"

#include "boot_shared.h"
#include "usb_device.h"

static void SystemClock_Config(void);
static int  app_is_valid(void);
static int  force_pin_asserted(void);
static void jump_to_application(void) __attribute__((noreturn));

int main(void)
{
    uint32_t magic = BOOT_MAGIC;
    int want_dfu;

    /* Consume the request so a DFU session is not re-entered on the next
     * reset. Do this before anything can fault. */
    BOOT_MAGIC = 0u;

    /*
     * A software reset (NVIC_SystemReset) resets the core but leaves the
     * peripherals running. If the application was mid-flight it may have
     * left TIM4, USART1 or USB enabled with their interrupts unmasked;
     * those would then fire into this bootloader's vector table, where
     * they resolve to Default_Handler and hang.
     *
     * Put the peripherals back to their reset state before anything else.
     */
    __disable_irq();
    for (uint32_t i = 0u; i < 8u; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }

    /* Pulse the APB/AHB peripheral resets so nothing is left half-configured
     * from the application. */
    RCC->APB1RSTR = 0xFFFFFFFFu;
    RCC->APB1RSTR = 0u;
    RCC->APB2RSTR = 0xFFFFFFFFu;
    RCC->APB2RSTR = 0u;

    __enable_irq();

    HAL_Init();
    SystemClock_Config();

    want_dfu = (magic == BOOT_MAGIC_DFU) ||
               force_pin_asserted() ||
               !app_is_valid();

    if (!want_dfu) {
        jump_to_application();
    }

    MX_USB_DEVICE_Init();

    for (;;) {
        /* The DFU class runs entirely from the USB interrupt. A successful
         * download ends with the host issuing a detach/reset, which the
         * class turns into a system reset. */
    }
}

/**
 * A programmed application has a valid initial stack pointer as its first
 * word. Erased flash reads as 0xFFFFFFFF, so this rejects a blank or
 * partially erased image and keeps us in DFU rather than jumping into
 * nothing.
 *
 * SRAM is 20 KB at 0x20000000; accept any SP inside it.
 */
static int app_is_valid(void)
{
    uint32_t sp = *(volatile uint32_t *)APP_BASE_ADDR;

    return (sp >= 0x20000000u) && (sp <= 0x20005000u);
}

/**
 * Detect the recovery jumper on connector pin 6 (SWDIO) to GND.
 *
 * Both PB14 and PB13 are sampled because the SWDIO/SWCLK silkscreen is
 * swapped on some clone variants; grounding whichever one is physically at
 * pin 6 triggers recovery either way. See boot_shared.h for why pin 6 is
 * used rather than pin 5.
 *
 * Neither pin is driven by this firmware or by a connected target, so the
 * test is a straightforward "pulled up, reads low means jumpered". No
 * disambiguation against another driven pin is needed.
 */
static int force_pin_asserted(void)
{
    GPIO_InitTypeDef gpio = {0};
    int asserted;

    __HAL_RCC_GPIOB_CLK_ENABLE();

    /* Sample with the internal pull-ups engaged, so unconnected pins are
     * unambiguously high. */
    gpio.Pin = BOOT_FORCE_GPIO_PIN | BOOT_FORCE_GPIO_PIN_ALT;
    gpio.Mode = GPIO_MODE_INPUT;
    gpio.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(BOOT_FORCE_GPIO_PORT, &gpio);

    /* Let the pull-ups charge the line capacitance before sampling. */
    HAL_Delay(5);

    asserted = (HAL_GPIO_ReadPin(BOOT_FORCE_GPIO_PORT, BOOT_FORCE_GPIO_PIN)
                == GPIO_PIN_RESET) ||
               (HAL_GPIO_ReadPin(BOOT_FORCE_GPIO_PORT, BOOT_FORCE_GPIO_PIN_ALT)
                == GPIO_PIN_RESET);

    HAL_GPIO_DeInit(BOOT_FORCE_GPIO_PORT,
                    BOOT_FORCE_GPIO_PIN | BOOT_FORCE_GPIO_PIN_ALT);

    return asserted;
}

/**
 * Hand over to the application.
 *
 * The application expects the same state it would see out of reset, so
 * every peripheral and interrupt this bootloader touched has to be undone
 * first. Anything left enabled would fire into the application's vector
 * table before it is ready.
 */
static void jump_to_application(void)
{
    uint32_t app_sp = *(volatile uint32_t *)APP_BASE_ADDR;
    uint32_t app_pc = *(volatile uint32_t *)(APP_BASE_ADDR + 4u);
    void (*app_entry)(void) = (void (*)(void))app_pc;
    uint32_t i;

    /* Stop SysTick before it can interrupt mid-handover. */
    SysTick->CTRL = 0u;
    SysTick->LOAD = 0u;
    SysTick->VAL = 0u;

    /* Undo clock and peripheral setup. */
    HAL_DeInit();

    /* Disable and clear every maskable interrupt. HAL_DeInit does not cover
     * the NVIC, and a pending IRQ would vector through the application's
     * table the instant interrupts are re-enabled. */
    __disable_irq();
    for (i = 0u; i < 8u; i++) {
        NVIC->ICER[i] = 0xFFFFFFFFu;
        NVIC->ICPR[i] = 0xFFFFFFFFu;
    }

    /* Point the vector table at the application. */
    SCB->VTOR = APP_BASE_ADDR;

    __DSB();
    __ISB();
    __enable_irq();

    /* Load the application's stack pointer, then enter it. */
    __set_MSP(app_sp);
    app_entry();

    /* app_entry() never returns; satisfy the noreturn contract. */
    for (;;) {
    }
}

/**
 * 72 MHz from the 8 MHz HSE, with USB fed 48 MHz as PLL/1.5.
 *
 * Identical to the application's configuration. USB will not enumerate
 * without exactly 48 MHz.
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
    osc.PLL.PLLMUL = RCC_PLL_MUL9;
    if (HAL_RCC_OscConfig(&osc) != HAL_OK) {
        Error_Handler();
    }

    clk.ClockType = RCC_CLOCKTYPE_HCLK | RCC_CLOCKTYPE_SYSCLK |
                    RCC_CLOCKTYPE_PCLK1 | RCC_CLOCKTYPE_PCLK2;
    clk.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
    clk.AHBCLKDivider = RCC_SYSCLK_DIV1;
    clk.APB1CLKDivider = RCC_HCLK_DIV2;
    clk.APB2CLKDivider = RCC_HCLK_DIV1;
    if (HAL_RCC_ClockConfig(&clk, FLASH_LATENCY_2) != HAL_OK) {
        Error_Handler();
    }

    periph.PeriphClockSelection = RCC_PERIPHCLK_USB;
    periph.UsbClockSelection = RCC_USBCLKSOURCE_PLL_DIV1_5;
    if (HAL_RCCEx_PeriphCLKConfig(&periph) != HAL_OK) {
        Error_Handler();
    }
}

void Error_Handler(void)
{
    __disable_irq();
    for (;;) {
    }
}

void HAL_MspInit(void)
{
    __HAL_RCC_AFIO_CLK_ENABLE();
    __HAL_RCC_PWR_CLK_ENABLE();

    /* Keep SWD available so the dongle can always be rescued over SWD. */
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
