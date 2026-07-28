/**
 * system_stm32f1xx.c - Minimal CMSIS system init.
 *
 * Only resets the clock tree to a known state. The real 72 MHz / 48 MHz USB
 * configuration is done by SystemClock_Config() in main.c.
 */

#include "stm32f1xx.h"

#include "boot_shared.h"

#if !defined(HSE_VALUE)
#define HSE_VALUE 8000000U
#endif

#if !defined(HSI_VALUE)
#define HSI_VALUE 8000000U
#endif

/*
 * Vector table offset from the start of flash.
 *
 * This file is shared by both images, and SystemInit() runs before main()
 * in each of them, so the offset has to match wherever the image was
 * linked to run:
 *
 *   bootloader (DFU_BOOTLOADER) -> 0x08000000, offset 0
 *   application                 -> 0x08004000, offset BOOTLOADER_SIZE
 *
 * Getting this wrong is silent and confusing: the application starts
 * normally, but every interrupt vectors through the bootloader's table
 * and lands in its Default_Handler.
 */
#ifdef DFU_BOOTLOADER
#define VECT_TAB_OFFSET 0x00000000U
#else
#define VECT_TAB_OFFSET BOOTLOADER_SIZE
#endif

uint32_t SystemCoreClock = 16000000U;

const uint8_t AHBPrescTable[16U] = {0, 0, 0, 0, 0, 0, 0, 0,
                                    1, 2, 3, 4, 6, 7, 8, 9};
const uint8_t APBPrescTable[8U] = {0, 0, 0, 0, 1, 2, 3, 4};

void SystemInit(void)
{
    /* Turn on HSI and select it as the system clock. */
    RCC->CR |= 0x00000001U;

    /* Clear SW, HPRE, PPRE1, PPRE2, ADCPRE and MCO. */
    RCC->CFGR &= 0xF8FF0000U;

    /* Clear HSEON, CSSON and PLLON. */
    RCC->CR &= 0xFEF6FFFFU;

    /* Clear HSEBYP. */
    RCC->CR &= 0xFFFBFFFFU;

    /* Clear PLLSRC, PLLXTPRE, PLLMUL and USBPRE. */
    RCC->CFGR &= 0xFF80FFFFU;

    /* Disable all interrupts and clear pending bits. */
    RCC->CIR = 0x009F0000U;

#ifdef VECT_TAB_SRAM
    SCB->VTOR = SRAM_BASE | VECT_TAB_OFFSET;
#else
    SCB->VTOR = FLASH_BASE | VECT_TAB_OFFSET;
#endif
}

/**
 * Recompute SystemCoreClock from the current register state.
 */
void SystemCoreClockUpdate(void)
{
    uint32_t tmp = 0U, pllmull = 0U, pllsource = 0U;

    tmp = RCC->CFGR & RCC_CFGR_SWS;

    switch (tmp) {
    case 0x00U: /* HSI */
        SystemCoreClock = HSI_VALUE;
        break;
    case 0x04U: /* HSE */
        SystemCoreClock = HSE_VALUE;
        break;
    case 0x08U: /* PLL */
        pllmull = RCC->CFGR & RCC_CFGR_PLLMULL;
        pllsource = RCC->CFGR & RCC_CFGR_PLLSRC;
        pllmull = (pllmull >> 18U) + 2U;

        if (pllsource == 0x00U) {
            /* HSI/2 feeds the PLL. */
            SystemCoreClock = (HSI_VALUE >> 1U) * pllmull;
        } else {
            if ((RCC->CFGR & RCC_CFGR_PLLXTPRE) != (uint32_t)RESET) {
                SystemCoreClock = (HSE_VALUE >> 1U) * pllmull;
            } else {
                SystemCoreClock = HSE_VALUE * pllmull;
            }
        }
        break;
    default:
        SystemCoreClock = HSI_VALUE;
        break;
    }

    tmp = AHBPrescTable[((RCC->CFGR & RCC_CFGR_HPRE) >> 4U)];
    SystemCoreClock >>= tmp;
}
