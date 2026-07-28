/**
 * boot_shared.h - Memory map and handshake shared by the bootloader and the
 * application. Both must be built against the same copy of this file.
 *
 * Flash layout (64 KB baseline, the safe common denominator for clones):
 *
 *   0x08000000  +--------------------+
 *               | Bootloader   16 KB |
 *   0x08004000  +--------------------+
 *               | Application  48 KB |
 *   0x08010000  +--------------------+
 *
 * On a 128 KB part the application region simply extends to 0x08020000; the
 * bootloader reports the true size to the DFU host at runtime.
 */

#ifndef BOOT_SHARED_H
#define BOOT_SHARED_H

#include <stdint.h>

/* ------------------------------------------------------------------ */
/* Flash map                                                           */
/* ------------------------------------------------------------------ */

#define FLASH_BASE_ADDR     0x08000000U
#define BOOTLOADER_SIZE     0x4000U      /* 16 KB */
#define APP_BASE_ADDR       (FLASH_BASE_ADDR + BOOTLOADER_SIZE)  /* 0x08004000 */

/* STM32F1 medium-density: 1 KB pages. Erase granularity for the DFU media. */
#define FLASH_PAGE_SIZE_B   0x400U

/* Factory-programmed flash size in KB, as a 16-bit value. */
#define FLASH_SIZE_REG      0x1FFFF7E0U

/* ------------------------------------------------------------------ */
/* Bootloader entry handshake                                          */
/* ------------------------------------------------------------------ */

/*
 * The application writes this magic word and resets to request DFU mode.
 * It lives at a fixed address at the very top of SRAM, outside every
 * section the linker allocates, so the startup code's .data/.bss init
 * cannot clobber it across the reset.
 *
 * Both linker scripts reserve the last 4 bytes of the 20 KB SRAM for it.
 */
#define BOOT_MAGIC_ADDR     0x20004FFCU
#define BOOT_MAGIC_DFU      0xB00710ADU

#define BOOT_MAGIC          (*(volatile uint32_t *)BOOT_MAGIC_ADDR)

/* ------------------------------------------------------------------ */
/* Recovery trigger                                                    */
/* ------------------------------------------------------------------ */

/*
 * Recovery jumper: connector pin 6 (SWDIO) to GND (pin 3 or 4) at power-up
 * forces DFU mode. This is the escape hatch when the application is bricked
 * and can no longer honour the host command.
 *
 * Why pin 6 and not pin 5 (SWIM)
 * ------------------------------
 * Pin 5 is the adapter's RX line, and that makes it a bad recovery pin for
 * two independent reasons:
 *
 *   1. It is one end of the loopback jumper (pin 1 to pin 5) used to test
 *      the finished adapter, so a loopback test looked identical to a
 *      recovery request.
 *   2. More seriously, in normal use pin 5 is wired to the target's TX.
 *      A target that holds its TX low at power-up - or is sitting in reset
 *      with an open-drain output - would drag the adapter into DFU mode
 *      every time it was plugged in, and it would stop working as a serial
 *      bridge for no visible reason.
 *
 * Pin 6 carries no signal in this firmware, so nothing external drives it
 * and the test is unambiguous.
 *
 * Silkscreen caveat
 * -----------------
 * On some MX-LINK units the SWDIO and SWCLK engravings are swapped, so the
 * pin physically labelled SWDIO may be PB13 rather than PB14. Both are
 * sampled and either one grounded triggers recovery, so the jumper works
 * regardless of which variant this is. Neither pin is used for anything
 * else here, and neither is an SWD pin (SWD stays on PA13/PA14), so
 * accepting both costs nothing.
 */
#define BOOT_FORCE_GPIO_PORT     GPIOB
#define BOOT_FORCE_GPIO_PIN      GPIO_PIN_14
#define BOOT_FORCE_GPIO_PIN_ALT  GPIO_PIN_13

/* USB VID/PID advertised while in DFU mode. 0x0483:0xDF11 is ST's standard
 * DFU pair, which dfu-util and STM32_Programmer_CLI recognise without any
 * extra configuration. */
#define DFU_USBD_VID        0x0483U
#define DFU_USBD_PID        0xDF11U

#endif /* BOOT_SHARED_H */
