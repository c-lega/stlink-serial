/**
 * uart_tx.h - Hardware UART transmitter on PB6 (RST pin) via USART1.
 *
 * PB6 is USART1_TX under the remapped pin assignment, so TX is a normal
 * hardware peripheral. Only the transmitter is enabled: USART1_RX would be
 * PB7, which is not routed to the connector on these clones.
 */

#ifndef UART_TX_H
#define UART_TX_H

#include <stdbool.h>
#include <stdint.h>

/* Transmit FIFO depth in bytes. Must be a power of two. */
#define UART_TX_BUF_SIZE 512u

/**
 * Configure USART1 TX on PB6 at the given baud rate, 8N1.
 * Safe to call again to change baud.
 */
void uart_tx_init(uint32_t baud);

/**
 * Queue bytes for transmission. Returns the number actually accepted,
 * which is less than len if the FIFO filled.
 */
uint32_t uart_tx_write(const uint8_t *data, uint32_t len);

/**
 * Free space in the transmit FIFO, in bytes.
 */
uint32_t uart_tx_space(void);

#endif /* UART_TX_H */
