/**
 * usbd_conf.h - USB device library configuration for the DFU bootloader.
 */

#ifndef USBD_CONF_H
#define USBD_CONF_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "boot_shared.h"
#include "main.h"
#include "stm32f1xx.h"
#include "stm32f1xx_hal.h"

#define USBD_MAX_NUM_INTERFACES     1U
#define USBD_MAX_NUM_CONFIGURATION  1U
#define USBD_MAX_STR_DESC_SIZ       512U
#define USBD_DEBUG_LEVEL            0U
#define USBD_SELF_POWERED           0U

/*
 * Required for DFU. The DfuSe memory-layout string
 * ("@Internal Flash /0x08000000/16*001Ka,...") is not one of the standard
 * string descriptors: it lives at index USBD_IDX_INTERFACE_STR + 1 and is
 * fetched through the class's GetUsrStrDescriptor hook.
 *
 * usbd_ctlreq.c compiles that hook out unless this is 1, and the request
 * then falls through to USBD_CtlError and STALLs. The host sees an empty
 * layout string and cannot work out what it is allowed to program:
 * dfu-util reports "Could not read name, sscanf returned 0" followed by
 * "Failed to parse memory layout".
 */
#define USBD_SUPPORT_USER_STRING_DESC 1U

/* Device index passed to USBD_Init; this build has a single FS instance. */
#define DEVICE_FS 0

/* ------------------------------------------------------------------ */
/* DFU class configuration                                             */
/* ------------------------------------------------------------------ */

/* One flash interface. */
#define USBD_DFU_MAX_ITF_NUM        1U

/* DFU block size. 1024 matches the F1 page size and keeps the RAM cost of
 * the class's transfer buffer modest at 20 KB total SRAM. */
#define USBD_DFU_XFER_SIZE          1024U

/* Where the class hands control after a successful download. Must match
 * the application's flash origin. */
#define USBD_DFU_APP_DEFAULT_ADD    APP_BASE_ADDR

/* Static allocation instead of malloc. The class data is a single fixed
 * object allocated once, so a heap buys nothing - and newlib's malloc
 * costs flash the 16 KB bootloader region cannot spare. */
void *USBD_static_malloc(uint32_t size);
void  USBD_static_free(void *p);

#define USBD_malloc  USBD_static_malloc
#define USBD_free    USBD_static_free
#define USBD_memset  memset
#define USBD_memcpy  memcpy
#define USBD_Delay   HAL_Delay

#if (USBD_DEBUG_LEVEL > 0U)
#define USBD_UsrLog(...) do { printf(__VA_ARGS__); printf("\n"); } while (0)
#else
#define USBD_UsrLog(...)
#endif

#if (USBD_DEBUG_LEVEL > 1U)
#define USBD_ErrLog(...) do { printf("ERROR: "); printf(__VA_ARGS__); printf("\n"); } while (0)
#else
#define USBD_ErrLog(...)
#endif

#if (USBD_DEBUG_LEVEL > 2U)
#define USBD_DbgLog(...) do { printf("DEBUG : "); printf(__VA_ARGS__); printf("\n"); } while (0)
#else
#define USBD_DbgLog(...)
#endif

#ifdef __cplusplus
}
#endif

#endif /* USBD_CONF_H */
