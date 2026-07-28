/**
 * soft_uart.h - Software UART receiver on PB8 (SWIM pin) via TIM4_CH3.
 *
 * PB8 has no UART peripheral, only TIM4_CH3. RX is therefore decoded from
 * hardware input-capture timestamps: the timer latches the count at every
 * edge, and the ISR converts the delta into a number of bit periods. There
 * is no polling loop and an idle line costs no CPU.
 *
 * Frame format is fixed 8N1. Baud is set at runtime from the USB CDC
 * SetLineCoding request.
 */

#ifndef SOFT_UART_H
#define SOFT_UART_H

#include <stdbool.h>
#include <stdint.h>

/* Receive FIFO depth in bytes. Must be a power of two. */
#define SOFT_UART_RX_BUF_SIZE 512u

/**
 * Configure TIM4_CH3 input capture on PB8 for the given baud rate.
 * Safe to call again to change baud; discards any partial frame in progress.
 */
void soft_uart_init(uint32_t baud);

/**
 * Pop one received byte.
 * Returns false if the FIFO is empty.
 */
bool soft_uart_read(uint8_t *byte);

/**
 * Number of bytes currently waiting in the receive FIFO.
 */
uint32_t soft_uart_available(void);

/**
 * Called from the TIM4 ISR on each captured edge. Not for application use.
 */
void soft_uart_edge_isr(void);

/**
 * Called from the TIM4 ISR on update/overflow, to time out a stalled frame.
 * Not for application use.
 */
void soft_uart_timeout_isr(void);

#endif /* SOFT_UART_H */
