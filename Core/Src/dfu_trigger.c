/**
 * dfu_trigger.c - Application-side entry into the DFU bootloader.
 *
 * Two host-driven paths, because each has a failure mode the other covers:
 *
 *   1. The 1200-baud touch. Opening the port at 1200 baud and closing it is
 *      the convention Arduino established, and every serial library can do
 *      it without sending data. Convenient, but a terminal that happens to
 *      use 1200 baud would trip it - which is why it is not a rate anyone
 *      uses for a real link here.
 *
 *   2. An in-band escape sequence. Immune to accidental baud settings, and
 *      works through a plain terminal, but the bytes must not appear in
 *      ordinary traffic. The sequence chosen is long and non-textual.
 *
 * Either way the handshake ends the same: write the magic word to the
 * reserved SRAM slot and reset. The bootloader reads it before anything
 * else and stays in DFU instead of launching the application.
 */

#include "dfu_trigger.h"

#include "boot_shared.h"
#include "stm32f1xx_hal.h"

/* Opening the port at this rate requests DFU. Deliberately a rate nothing
 * would use for real traffic on this adapter. */
#define DFU_MAGIC_BAUD  1200u

/* In-band escape sequence. Starts with a NUL and contains bytes that do not
 * occur in ordinary text, so console output cannot produce it by accident. */
static const uint8_t k_escape[] = {0x00, 0x1B, 'D', 'F', 'U', '!', 0x1B, 0x00};

static uint32_t s_matched;

void dfu_trigger_reboot(void)
{
    BOOT_MAGIC = BOOT_MAGIC_DFU;

    /* Push the write out before the core is reset. Without this the store
     * can still be sitting in the write buffer when the reset lands. */
    __DSB();

    NVIC_SystemReset();

    for (;;) {
    }
}

bool dfu_trigger_check_baud(uint32_t baud)
{
    return baud == DFU_MAGIC_BAUD;
}

bool dfu_trigger_check_bytes(const uint8_t *data, uint32_t len)
{
    uint32_t i;

    for (i = 0u; i < len; i++) {
        if (data[i] == k_escape[s_matched]) {
            s_matched++;
            if (s_matched == sizeof(k_escape)) {
                s_matched = 0u;
                return true;
            }
        } else {
            /* Restart the match, but allow this byte to begin a new one so
             * a repeated lead-in byte is not swallowed. */
            s_matched = (data[i] == k_escape[0]) ? 1u : 0u;
        }
    }

    return false;
}
