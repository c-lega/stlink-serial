/**
 * usbd_dfu_flash.h - Internal-flash media driver for the DFU class.
 */

#ifndef USBD_DFU_FLASH_H
#define USBD_DFU_FLASH_H

#ifdef __cplusplus
extern "C" {
#endif

#include "usbd_dfu.h"

/* Host poll-timeout hints, in milliseconds. The F1 erases a 1 KB page in
 * well under 50 ms and programs a halfword in tens of microseconds; these
 * are generous so a slow clone die never trips a host timeout. */
#define FLASH_ERASE_TIME    50U
#define FLASH_PROGRAM_TIME  50U

extern USBD_DFU_MediaTypeDef USBD_DFU_Flash_fops;

/**
 * Build the DFU interface descriptor string from the detected flash size.
 * Must be called before MX_USB_DEVICE_Init().
 */
void Flash_If_BuildDescriptor(void);

#ifdef __cplusplus
}
#endif

#endif /* USBD_DFU_FLASH_H */
