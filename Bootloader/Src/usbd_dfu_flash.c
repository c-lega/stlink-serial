/**
 * usbd_dfu_flash.c - Internal-flash media driver for the DFU class.
 *
 * Exposes the application region (0x08004000 upward) to the DFU host. The
 * bootloader's own 16 KB is deliberately not exposed and is refused if a
 * host tries to write it anyway, so a bad image can never destroy the
 * recovery path.
 *
 * The advertised size follows the factory flash-size register, so a 128 KB
 * clone offers the full 112 KB of application space while a 64 KB part
 * offers 48 KB.
 */

#include "usbd_dfu_flash.h"

#include "boot_shared.h"

/* Descriptor string format, per the DFU/DfuSe convention:
 *   @<name>/<start address>/<sector count>*<sector size><type>
 * Filled in at runtime once the real flash size is known. */
static char s_desc_str[64];

static uint16_t Flash_If_Init(void);
static uint16_t Flash_If_Erase(uint32_t Add);
static uint16_t Flash_If_DeInit(void);
static uint16_t Flash_If_Write(uint8_t *src, uint8_t *dest, uint32_t Len);
static uint8_t *Flash_If_Read(uint8_t *src, uint8_t *dest, uint32_t Len);
static uint16_t Flash_If_GetStatus(uint32_t Add, uint8_t Cmd, uint8_t *buffer);

USBD_DFU_MediaTypeDef USBD_DFU_Flash_fops = {
    (uint8_t *)s_desc_str,
    Flash_If_Init,
    Flash_If_DeInit,
    Flash_If_Erase,
    Flash_If_Write,
    Flash_If_Read,
    Flash_If_GetStatus,
};

/**
 * Total flash in bytes, from the factory-programmed size register.
 * Clamped to a sane range: some clone dies report nonsense here.
 */
static uint32_t flash_total_bytes(void)
{
    uint16_t kb = *(volatile uint16_t *)FLASH_SIZE_REG;

    if (kb != 64u && kb != 128u) {
        /* Unknown or garbage - assume the safe minimum. */
        kb = 64u;
    }

    return (uint32_t)kb * 1024u;
}

/**
 * Number of 1 KB pages available to the application.
 */
static uint32_t app_page_count(void)
{
    return (flash_total_bytes() - BOOTLOADER_SIZE) / FLASH_PAGE_SIZE_B;
}

/**
 * Reject anything outside the application region. This is what stops a
 * malformed or misaddressed image from overwriting the bootloader.
 */
static int addr_in_app_region(uint32_t addr)
{
    uint32_t end = FLASH_BASE_ADDR + flash_total_bytes();

    return (addr >= APP_BASE_ADDR) && (addr < end);
}

/**
 * Append a 2- or 3-digit decimal number. Returns the new write offset.
 *
 * Hand-rolled rather than using snprintf: pulling in newlib's formatted
 * output drags the whole stdio and malloc machinery into the image, which
 * costs several KB the 16 KB bootloader region cannot spare.
 */
static uint32_t append_u32(char *dst, uint32_t pos, uint32_t value)
{
    char digits[8];
    uint32_t n = 0u;

    if (value == 0u) {
        digits[n++] = '0';
    }
    while (value > 0u && n < sizeof(digits)) {
        digits[n++] = (char)('0' + (value % 10u));
        value /= 10u;
    }

    /* DfuSe expects at least two digits for the sector count. */
    if (n < 2u) {
        dst[pos++] = '0';
    }

    while (n > 0u) {
        dst[pos++] = digits[--n];
    }

    return pos;
}

static uint32_t append_str(char *dst, uint32_t pos, const char *src)
{
    while (*src != '\0') {
        dst[pos++] = *src++;
    }
    return pos;
}

void Flash_If_BuildDescriptor(void)
{
    /* e.g. "@Internal Flash /0x08000000/16*001Ka,48*001Kg"
     *
     * The bootloader pages are advertised as 'a' (readable only) and the
     * application pages as 'g' (readable, erasable, writable). Hosts such
     * as dfu-util and STM32_Programmer_CLI honour this and will not target
     * the protected region. */
    uint32_t pos = 0u;

    pos = append_str(s_desc_str, pos, "@Internal Flash /0x08000000/");
    pos = append_u32(s_desc_str, pos, BOOTLOADER_SIZE / FLASH_PAGE_SIZE_B);
    pos = append_str(s_desc_str, pos, "*001Ka,");
    pos = append_u32(s_desc_str, pos, app_page_count());
    pos = append_str(s_desc_str, pos, "*001Kg");

    s_desc_str[pos] = '\0';
}

static uint16_t Flash_If_Init(void)
{
    return (HAL_FLASH_Unlock() == HAL_OK) ? USBD_OK : USBD_FAIL;
}

static uint16_t Flash_If_DeInit(void)
{
    return (HAL_FLASH_Lock() == HAL_OK) ? USBD_OK : USBD_FAIL;
}

static uint16_t Flash_If_Erase(uint32_t Add)
{
    FLASH_EraseInitTypeDef erase = {0};
    uint32_t page_error = 0u;

    if (!addr_in_app_region(Add)) {
        return USBD_FAIL;
    }

    erase.TypeErase = FLASH_TYPEERASE_PAGES;
    erase.PageAddress = Add;
    erase.NbPages = 1u;

    if (HAL_FLASHEx_Erase(&erase, &page_error) != HAL_OK) {
        return USBD_FAIL;
    }

    return USBD_OK;
}

static uint16_t Flash_If_Write(uint8_t *src, uint8_t *dest, uint32_t Len)
{
    uint32_t i;

    if (!addr_in_app_region((uint32_t)dest) ||
        !addr_in_app_region((uint32_t)dest + Len - 1u)) {
        return USBD_FAIL;
    }

    /* The F1 programs 16 bits at a time. DFU transfers are 1024-byte
     * aligned chunks, so a trailing odd byte only appears on the final
     * block of an odd-length image; pad it with 0xFF. */
    for (i = 0u; i < Len; i += 2u) {
        uint16_t half;

        if ((i + 1u) < Len) {
            half = (uint16_t)src[i] | ((uint16_t)src[i + 1u] << 8);
        } else {
            half = (uint16_t)src[i] | 0xFF00u;
        }

        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_HALFWORD,
                              (uint32_t)dest + i, half) != HAL_OK) {
            return USBD_FAIL;
        }
    }

    return USBD_OK;
}

static uint8_t *Flash_If_Read(uint8_t *src, uint8_t *dest, uint32_t Len)
{
    uint32_t i;

    /* Reads are permitted across the whole device, including the
     * bootloader, which makes verification and backup possible. */
    for (i = 0u; i < Len; i++) {
        dest[i] = *(volatile uint8_t *)((uint32_t)src + i);
    }

    return dest;
}

static uint16_t Flash_If_GetStatus(uint32_t Add, uint8_t Cmd, uint8_t *buffer)
{
    (void)Add;

    switch (Cmd) {
    case DFU_MEDIA_PROGRAM:
        /* Timings in ms, little-endian 24-bit, as the host's poll hint. */
        buffer[1] = (uint8_t)FLASH_PROGRAM_TIME;
        buffer[2] = 0u;
        buffer[3] = 0u;
        break;

    case DFU_MEDIA_ERASE:
    default:
        buffer[1] = (uint8_t)FLASH_ERASE_TIME;
        buffer[2] = 0u;
        buffer[3] = 0u;
        break;
    }

    return USBD_OK;
}
