/**
 * uart_tx.c - Hardware UART transmitter on PB6 (RST pin) via USART1.
 *
 * USART1 default pins are PA9/PA10; the full remap moves TX/RX to PB6/PB7.
 * We take the remap for TX and simply never enable RX, since PB7 is not
 * available on the connector.
 */

#include "uart_tx.h"

#include "stm32f1xx_hal.h"

static UART_HandleTypeDef huart1;

/* Transmit FIFO. Producer is the main loop, consumer is the ISR. */
static volatile uint8_t s_tx_buf[UART_TX_BUF_SIZE];
static volatile uint32_t s_tx_head;
static volatile uint32_t s_tx_tail;

void uart_tx_init(uint32_t baud)
{
    GPIO_InitTypeDef gpio = {0};

    if (baud == 0u) {
        baud = 115200u;
    }

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_AFIO_CLK_ENABLE();
    __HAL_RCC_USART1_CLK_ENABLE();

    /* Move USART1 from PA9/PA10 to PB6/PB7. */
    __HAL_AFIO_REMAP_USART1_ENABLE();

    /* PB6 = USART1_TX. Push-pull so it can drive the target's RX cleanly. */
    gpio.Pin = GPIO_PIN_6;
    gpio.Mode = GPIO_MODE_AF_PP;
    gpio.Speed = GPIO_SPEED_FREQ_HIGH;
    HAL_GPIO_Init(GPIOB, &gpio);

    huart1.Instance = USART1;
    huart1.Init.BaudRate = baud;
    huart1.Init.WordLength = UART_WORDLENGTH_8B;
    huart1.Init.StopBits = UART_STOPBITS_1;
    huart1.Init.Parity = UART_PARITY_NONE;
    /* TX only: PB7 (RX) is not brought out on the connector. */
    huart1.Init.Mode = UART_MODE_TX;
    huart1.Init.HwFlowCtl = UART_HWCONTROL_NONE;
    huart1.Init.OverSampling = UART_OVERSAMPLING_16;
    HAL_UART_Init(&huart1);

    HAL_NVIC_SetPriority(USART1_IRQn, 1, 0);
    HAL_NVIC_EnableIRQ(USART1_IRQn);
}

uint32_t uart_tx_space(void)
{
    uint32_t used = (s_tx_head - s_tx_tail) & (UART_TX_BUF_SIZE - 1u);
    return (UART_TX_BUF_SIZE - 1u) - used;
}

uint32_t uart_tx_write(const uint8_t *data, uint32_t len)
{
    uint32_t written = 0u;

    while (written < len) {
        uint32_t next = (s_tx_head + 1u) & (UART_TX_BUF_SIZE - 1u);
        if (next == s_tx_tail) {
            break; /* FIFO full */
        }
        s_tx_buf[s_tx_head] = data[written];
        s_tx_head = next;
        written++;
    }

    /* Kick the transmitter. If TXE is already enabled the ISR is draining
     * the FIFO and will pick these up on its own. */
    if (written > 0u) {
        __HAL_UART_ENABLE_IT(&huart1, UART_IT_TXE);
    }

    return written;
}

/**
 * USART1 interrupt. Feeds the data register from the FIFO and disables the
 * TXE interrupt once the FIFO drains, so an idle link costs no CPU.
 */
void USART1_IRQHandler(void)
{
    if (__HAL_UART_GET_FLAG(&huart1, UART_FLAG_TXE) &&
        __HAL_UART_GET_IT_SOURCE(&huart1, UART_IT_TXE)) {

        if (s_tx_tail == s_tx_head) {
            __HAL_UART_DISABLE_IT(&huart1, UART_IT_TXE);
        } else {
            USART1->DR = s_tx_buf[s_tx_tail];
            s_tx_tail = (s_tx_tail + 1u) & (UART_TX_BUF_SIZE - 1u);
        }
    }
}
