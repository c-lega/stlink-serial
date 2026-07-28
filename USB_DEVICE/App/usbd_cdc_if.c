/**
 * usbd_cdc_if.c - CDC-ACM interface glue for the serial bridge.
 *
 * Two jobs:
 *   1. Host -> target: bytes arriving on the CDC OUT endpoint are pushed
 *      into the USART1 TX FIFO.
 *   2. Line coding: the host's requested baud rate is captured from
 *      SetLineCoding and handed to the main loop, which reconfigures both
 *      the hardware TX and the software RX.
 */

#include "usbd_cdc_if.h"

#include "dfu_trigger.h"
#include "soft_uart.h"
#include "status_led.h"
#include "uart_tx.h"

/* Set by SetLineCoding, consumed by the main loop. */
extern volatile uint32_t g_requested_baud;

/* Raised when the host asks for DFU mode. Acted on by the main loop rather
 * than here, so the reset does not happen inside the USB interrupt with a
 * control transfer still in flight. */
extern volatile bool g_dfu_requested;

#define APP_RX_DATA_SIZE 512
#define APP_TX_DATA_SIZE 512

static uint8_t UserRxBufferFS[APP_RX_DATA_SIZE];
static uint8_t UserTxBufferFS[APP_TX_DATA_SIZE];

/* Mirrors the host's view of the line. Only the baud field drives real
 * behaviour; the frame format is fixed at 8N1 because the software RX
 * decoder assumes it. */
static USBD_CDC_LineCodingTypeDef s_line_coding = {
    115200, /* baud rate */
    0,      /* stop bits: 1 */
    0,      /* parity: none */
    8,      /* data bits */
};

extern USBD_HandleTypeDef hUsbDeviceFS;

static int8_t CDC_Init_FS(void);
static int8_t CDC_DeInit_FS(void);
static int8_t CDC_Control_FS(uint8_t cmd, uint8_t *pbuf, uint16_t length);
static int8_t CDC_Receive_FS(uint8_t *pbuf, uint32_t *Len);

USBD_CDC_ItfTypeDef USBD_Interface_fops_FS = {
    CDC_Init_FS,
    CDC_DeInit_FS,
    CDC_Control_FS,
    CDC_Receive_FS,
};

static int8_t CDC_Init_FS(void)
{
    USBD_CDC_SetTxBuffer(&hUsbDeviceFS, UserTxBufferFS, 0);
    USBD_CDC_SetRxBuffer(&hUsbDeviceFS, UserRxBufferFS);
    return USBD_OK;
}

static int8_t CDC_DeInit_FS(void)
{
    return USBD_OK;
}

static int8_t CDC_Control_FS(uint8_t cmd, uint8_t *pbuf, uint16_t length)
{
    UNUSED(length);

    switch (cmd) {
    case CDC_SET_LINE_CODING:
        /* Little-endian 32-bit baud followed by stop/parity/data bytes. */
        s_line_coding.bitrate = (uint32_t)pbuf[0] |
                                ((uint32_t)pbuf[1] << 8) |
                                ((uint32_t)pbuf[2] << 16) |
                                ((uint32_t)pbuf[3] << 24);
        s_line_coding.format = pbuf[4];
        s_line_coding.paritytype = pbuf[5];
        s_line_coding.datatype = pbuf[6];

        /* The 1200-baud touch is a DFU request, not a real rate change. */
        if (dfu_trigger_check_baud(s_line_coding.bitrate)) {
            g_dfu_requested = true;
            break;
        }

        /* Clamp to what the software RX decoder can actually follow. Above
         * 115200 the per-edge ISR has too little headroom. */
        if (s_line_coding.bitrate >= 300u && s_line_coding.bitrate <= 115200u) {
            g_requested_baud = s_line_coding.bitrate;
        }
        break;

    case CDC_GET_LINE_CODING:
        pbuf[0] = (uint8_t)(s_line_coding.bitrate);
        pbuf[1] = (uint8_t)(s_line_coding.bitrate >> 8);
        pbuf[2] = (uint8_t)(s_line_coding.bitrate >> 16);
        pbuf[3] = (uint8_t)(s_line_coding.bitrate >> 24);
        pbuf[4] = s_line_coding.format;
        pbuf[5] = s_line_coding.paritytype;
        pbuf[6] = s_line_coding.datatype;
        break;

    /* DTR/RTS carry no meaning on a 3-wire link, but the host still sends
     * them and expects them acknowledged. The ST CDC class does not pass
     * wValue through to this callback, so DTR itself is not visible here;
     * the status LED uses the USB configured state instead. */
    case CDC_SET_CONTROL_LINE_STATE:
    case CDC_SEND_BREAK:
    default:
        break;
    }

    return USBD_OK;
}

/**
 * Host -> target. Queue into the USART1 TX FIFO and immediately re-arm the
 * endpoint so the host is not throttled by our copy.
 */
static int8_t CDC_Receive_FS(uint8_t *Buf, uint32_t *Len)
{
    /* Watch the host-to-target stream for the DFU escape sequence. The
     * bytes are still forwarded: if this turns out not to be a trigger,
     * the target must not have lost them. */
    if (dfu_trigger_check_bytes(Buf, *Len)) {
        g_dfu_requested = true;
    }

    if (*Len > 0u) {
        status_led_activity();
    }

    uart_tx_write(Buf, *Len);

    USBD_CDC_SetRxBuffer(&hUsbDeviceFS, &Buf[0]);
    USBD_CDC_ReceivePacket(&hUsbDeviceFS);
    return USBD_OK;
}

/**
 * Target -> host. Returns USBD_BUSY if the previous packet is still in
 * flight; the caller retries.
 */
uint8_t CDC_Transmit_FS(uint8_t *Buf, uint16_t Len)
{
    USBD_CDC_HandleTypeDef *hcdc =
        (USBD_CDC_HandleTypeDef *)hUsbDeviceFS.pClassData;

    if (hcdc == NULL) {
        return USBD_FAIL;
    }
    if (hcdc->TxState != 0) {
        return USBD_BUSY;
    }

    USBD_CDC_SetTxBuffer(&hUsbDeviceFS, Buf, Len);
    return USBD_CDC_TransmitPacket(&hUsbDeviceFS);
}
