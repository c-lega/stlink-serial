/**
 * soft_uart.c - Software UART receiver on PB8 (SWIM pin) via TIM4_CH3.
 *
 * Decoding strategy
 * -----------------
 * UART line coding is NRZ: a byte is a run of same-valued bit periods, and
 * transitions only happen where consecutive bits differ. So instead of
 * sampling at the bit rate, we timestamp every edge and work out how many
 * bit periods it spanned. A whole 8N1 frame generates at most 9 edges and
 * often far fewer, which is much cheaper than 10 sample interrupts.
 *
 *   idle ‾‾‾|___ start |  d0 d1 d2 d3 d4 d5 d6 d7 | stop ‾‾‾ idle
 *           ^ falling edge arms the frame
 *
 * On each edge we compute delta = capture - last_capture, convert to a bit
 * count, and shift that many copies of the *previous* level into the frame.
 * The level that produced the run is the level held before this edge, which
 * is the inverse of the level we just transitioned to.
 *
 * A frame that stops mid-way (because the remaining bits are all the same
 * value, so no further edge occurs) is completed by the timer overflow ISR
 * acting as an idle timeout.
 *
 * Timing
 * ------
 * TIM4 runs from the 72 MHz APB1 timer clock with prescaler 1. One bit at
 * 115200 baud is 72e6/115200 = 625 ticks, so rounding error is well under
 * 1% and the design point is comfortable. Lower baud rates only get more
 * margin.
 */

#include "soft_uart.h"

#include "stm32f1xx_hal.h"

/* Timer input clock. TIM4 is on APB1; with APB1 prescaled to 36 MHz the
 * timer clock is doubled back to 72 MHz per the STM32F1 clock tree. */
#define SOFT_UART_TIMER_CLK_HZ 72000000u

/* Frame is 8N1: 1 start + 8 data + 1 stop. */
#define SOFT_UART_DATA_BITS 8u
#define SOFT_UART_FRAME_BITS (1u + SOFT_UART_DATA_BITS + 1u)

/* Set to 1 if the line is inverted ahead of PB8 (idle low instead of the
 * UART-standard idle high). Flips the sense of every captured level so the
 * rest of the decoder can keep assuming idle == 1. */
#define SOFT_UART_INVERT 0

static TIM_HandleTypeDef htim4;

/* Ticks per bit period, derived from the configured baud rate. */
static uint32_t s_ticks_per_bit = 625u;
/* Half a bit period, used to round the tick delta to the nearest bit count. */
static uint32_t s_half_bit = 312u;
/* Idle timeout: a whole frame plus half a bit of slack, measured from the
 * start edge. Long enough that a legitimate frame is never cut short, short
 * enough that the byte reaches the host promptly. */
static uint32_t s_frame_timeout_ticks = 625u * SOFT_UART_FRAME_BITS + 312u;
/* Timer prescaler chosen so a whole frame fits the 16-bit counter. */
static uint32_t s_prescaler;

static void soft_uart_arm_timeout(uint32_t from);
static void soft_uart_disarm_timeout(void);

/* Receive FIFO. Single producer (ISR), single consumer (main loop), so the
 * head/tail pair needs no locking as long as each side owns one index. */
static volatile uint8_t s_rx_buf[SOFT_UART_RX_BUF_SIZE];
static volatile uint32_t s_rx_head;
static volatile uint32_t s_rx_tail;

/* Frame assembly state. */
static volatile bool s_frame_active;   /* true between start bit and stop bit */
static volatile uint32_t s_last_capture;
static volatile uint32_t s_bits_taken; /* bits shifted in so far, incl. start */
static volatile uint32_t s_shift_reg;
static volatile uint8_t s_last_level;  /* line level after the previous edge */

static void soft_uart_push(uint8_t byte)
{
    uint32_t next = (s_rx_head + 1u) & (SOFT_UART_RX_BUF_SIZE - 1u);

    /* Drop on overflow rather than corrupting the tail. A full FIFO means
     * the USB side is not draining, which is a host problem, not ours. */
    if (next != s_rx_tail) {
        s_rx_buf[s_rx_head] = byte;
        s_rx_head = next;
    }
}

/**
 * Shift `count` bits of value `level` into the frame under construction,
 * emitting a byte once all 10 bit positions are accounted for.
 */
static void soft_uart_shift_bits(uint32_t count, uint8_t level)
{
    while (count-- > 0u) {
        if (s_bits_taken >= SOFT_UART_FRAME_BITS) {
            break;
        }

        /* Bit 0 is the start bit and carries no data; bits 1..8 are the
         * data bits, LSB first; bit 9 is the stop bit. */
        if (s_bits_taken >= 1u && s_bits_taken <= SOFT_UART_DATA_BITS) {
            s_shift_reg >>= 1u;
            if (level != 0u) {
                s_shift_reg |= 0x80u;
            }
        }

        s_bits_taken++;

        if (s_bits_taken >= SOFT_UART_FRAME_BITS) {
            /* Stop bit position reached. A framing error (stop bit low)
             * means we mis-locked; drop the byte rather than pass on
             * garbage. `level` here is the level of the stop bit. */
            if (level != 0u) {
                soft_uart_push((uint8_t)(s_shift_reg & 0xFFu));
            }
            s_frame_active = false;
        }
    }
}

/**
 * Arm the idle timeout to fire once, one full frame plus a margin after
 * `from` (a capture timestamp).
 *
 * This has to be anchored to the frame, not to the free-running counter.
 * TIM4 counts continuously 0..0xFFFF and its update event bears no relation
 * to where a frame started, so using it as the timeout would cut frames off
 * mid-byte whenever one happened to begin near the top of the count.
 *
 * CH4 is used as a plain output compare with no pin attached: it is purely
 * an interrupt source. CH3 stays free for the input capture.
 */
static void soft_uart_arm_timeout(uint32_t from)
{
    uint32_t at = (from + s_frame_timeout_ticks) & 0xFFFFu;

    TIM4->CCR4 = at;
    __HAL_TIM_CLEAR_FLAG(&htim4, TIM_FLAG_CC4);
    __HAL_TIM_ENABLE_IT(&htim4, TIM_IT_CC4);
}

static void soft_uart_disarm_timeout(void)
{
    __HAL_TIM_DISABLE_IT(&htim4, TIM_IT_CC4);
    __HAL_TIM_CLEAR_FLAG(&htim4, TIM_FLAG_CC4);
}

/**
 * Finish a frame whose trailing bits are all idle-high and therefore
 * produced no further edge. Called from the idle timeout.
 */
static void soft_uart_flush_frame(void)
{
    if (!s_frame_active) {
        return;
    }

    /* Everything still outstanding must be high: the line has settled at
     * idle, and idle is high. That covers the remaining data bits plus the
     * stop bit. */
    soft_uart_shift_bits(SOFT_UART_FRAME_BITS - s_bits_taken, 1u);
    s_frame_active = false;
}

void soft_uart_init(uint32_t baud)
{
    TIM_IC_InitTypeDef ic = {0};
    GPIO_InitTypeDef gpio = {0};

    if (baud == 0u) {
        baud = 115200u;
    }

    /*
     * Pick a prescaler such that a whole frame fits inside the 16-bit
     * counter, with room to spare for the idle timeout.
     *
     * This matters more than it looks. TIM4 is 16-bit, so at 72 MHz with no
     * prescaler one bit at 9600 baud is 7500 ticks and a 10-bit frame is
     * 75000 - longer than the counter's 65536 range. The edge-to-edge delta
     * then wraps, the bit-count arithmetic silently produces nonsense, and
     * low baud rates decode to garbage while fast ones look perfect.
     *
     * Budget the frame plus its timeout into about 3/4 of the range.
     */
    {
        uint32_t prescaler = 0u;
        uint32_t ticks;

        for (;;) {
            uint32_t clk = SOFT_UART_TIMER_CLK_HZ / (prescaler + 1u);

            ticks = clk / baud;
            if ((ticks * (SOFT_UART_FRAME_BITS + 2u)) < 0xC000u) {
                break;
            }
            prescaler++;
        }

        s_prescaler = prescaler;
        s_ticks_per_bit = ticks;
    }

    s_half_bit = s_ticks_per_bit / 2u;

    /* One whole frame plus half a bit of slack, measured from the start
     * edge. The prescaler above guarantees this fits the counter. */
    s_frame_timeout_ticks = s_ticks_per_bit * SOFT_UART_FRAME_BITS + s_half_bit;

    /* Abandon any frame that was mid-flight at the old baud rate. */
    s_frame_active = false;
    s_bits_taken = 0u;
    s_shift_reg = 0u;
    s_last_level = 1u;

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_TIM4_CLK_ENABLE();

    /* PB8 = TIM4_CH3. Floating input: the line already has a 680R pull-up
     * (R10) on the clone, and an internal pull would fight a low-driving
     * target for no benefit. */
    gpio.Pin = GPIO_PIN_8;
    gpio.Mode = GPIO_MODE_AF_INPUT;
    gpio.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(GPIOB, &gpio);

    /* Free-running at full timer clock over the whole 16-bit range. The
     * counter is only a timebase here; the idle timeout is a compare on CH4
     * armed per frame, not the update event. */
    htim4.Instance = TIM4;
    htim4.Init.Prescaler = s_prescaler;
    htim4.Init.CounterMode = TIM_COUNTERMODE_UP;
    htim4.Init.Period = 0xFFFFu;
    htim4.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
    htim4.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
    HAL_TIM_IC_Init(&htim4);

    /* Capture on both edges. TIM4_CH3 has no direct both-edge mode on the
     * F1, so we flip the polarity in the ISR after every capture. */
    ic.ICPolarity = TIM_INPUTCHANNELPOLARITY_FALLING;
    ic.ICSelection = TIM_ICSELECTION_DIRECTTI;
    ic.ICPrescaler = TIM_ICPSC_DIV1;
    ic.ICFilter = 0x3u; /* light digital filter, rejects short glitches */
    HAL_TIM_IC_ConfigChannel(&htim4, &ic, TIM_CHANNEL_3);

    /* CH4 is the per-frame idle timeout. Nothing is routed to a pin; the
     * compare exists only to raise an interrupt at a chosen tick. */
    {
        TIM_OC_InitTypeDef oc = {0};

        oc.OCMode = TIM_OCMODE_TIMING;
        oc.Pulse = 0u;
        oc.OCPolarity = TIM_OCPOLARITY_HIGH;
        oc.OCFastMode = TIM_OCFAST_DISABLE;
        HAL_TIM_OC_ConfigChannel(&htim4, &oc, TIM_CHANNEL_4);
    }

    HAL_NVIC_SetPriority(TIM4_IRQn, 0, 0);
    HAL_NVIC_EnableIRQ(TIM4_IRQn);

    HAL_TIM_IC_Start_IT(&htim4, TIM_CHANNEL_3);

    /* The timeout interrupt is enabled per frame, not here. */
    soft_uart_disarm_timeout();
}

void soft_uart_edge_isr(void)
{
    uint32_t capture = HAL_TIM_ReadCapturedValue(&htim4, TIM_CHANNEL_3);
    uint32_t polarity = TIM4->CCER & TIM_CCER_CC3P;
    /* We captured on the edge selected by the current polarity. Falling
     * polarity (CC3P set) means the line is now low, and vice versa. */
    uint8_t new_level = (polarity != 0u) ? 0u : 1u;
#if SOFT_UART_INVERT
    new_level ^= 1u;
#endif

    if (!s_frame_active) {
        /* Only a falling edge from idle-high can be a start bit. */
        if (new_level == 0u) {
            s_frame_active = true;
            s_bits_taken = 0u;
            s_shift_reg = 0u;
            s_last_level = 0u;

            /*
             * The reference timestamp is the captured value, never CNT.
             * CNT has already advanced by the interrupt latency by the time
             * this code runs, and that latency is not constant. Anchoring to
             * the hardware capture is what makes this decoder immune to it.
             */
            s_last_capture = capture;

            /* Arm the idle timeout to expire a little over one frame from
             * this edge, rather than at a fixed point in a free-running
             * count that has no relation to where the frame began. */
            soft_uart_arm_timeout(capture);
        }
    } else {
        /* 16-bit counter wraps naturally; the mask keeps the delta correct
         * across a wrap. */
        uint32_t delta = (capture - s_last_capture) & 0xFFFFu;

        /* Round to nearest whole bit period. */
        uint32_t bits = (delta + s_half_bit) / s_ticks_per_bit;

        if (bits == 0u) {
            /* Sub-bit glitch that survived the filter. Ignore it and keep
             * the reference timestamp so timing does not drift. */
            bits = 0u;
        } else {
            /* The run that just ended was held at the previous level. */
            soft_uart_shift_bits(bits, s_last_level);
        }

        s_last_capture = capture;
        s_last_level = new_level;

        /* If the stop bit closed the frame, cancel the idle timeout so it
         * cannot fire partway into the next one. */
        if (!s_frame_active) {
            soft_uart_disarm_timeout();

            /* Back-to-back bytes: the stop bit's high run can end on this
             * very edge if the next byte's start bit follows with no idle
             * gap at all. That single falling edge both closes this frame
             * (handled by shift_bits above) and opens the next one. If we
             * don't arm it here, this edge is consumed by frame N and the
             * next edge (byte N+1's first data-bit transition) is wrongly
             * treated as a start-bit search instead of mid-frame data. */
            if (new_level == 0u) {
                s_frame_active = true;
                s_bits_taken = 0u;
                s_shift_reg = 0u;
                s_last_level = 0u;
                soft_uart_arm_timeout(capture);
            }
        }
    }

    /* Flip polarity to catch the opposite edge next. */
    if (polarity != 0u) {
        TIM4->CCER &= ~TIM_CCER_CC3P;
    } else {
        TIM4->CCER |= TIM_CCER_CC3P;
    }
}

void soft_uart_timeout_isr(void)
{
    soft_uart_disarm_timeout();

    /* A whole frame time elapsed since the start bit without the frame
     * completing, which means its remaining bits were all idle-high and
     * produced no edge. Close it out. */
    if (s_frame_active) {
        soft_uart_flush_frame();
    }

    /* Re-arm for a start bit: expect a falling edge from idle. */
    TIM4->CCER |= TIM_CCER_CC3P;
    s_last_level = 1u;
}

bool soft_uart_read(uint8_t *byte)
{
    if (s_rx_tail == s_rx_head) {
        return false;
    }

    *byte = s_rx_buf[s_rx_tail];
    s_rx_tail = (s_rx_tail + 1u) & (SOFT_UART_RX_BUF_SIZE - 1u);
    return true;
}

uint32_t soft_uart_available(void)
{
    return (s_rx_head - s_rx_tail) & (SOFT_UART_RX_BUF_SIZE - 1u);
}

/**
 * TIM4 interrupt. Dispatches capture and overflow to the decoder.
 */
void TIM4_IRQHandler(void)
{
    if (__HAL_TIM_GET_FLAG(&htim4, TIM_FLAG_CC3) &&
        __HAL_TIM_GET_IT_SOURCE(&htim4, TIM_IT_CC3)) {
        /* Reading CCR3 clears CC3IF in hardware, so the flag is not cleared
         * explicitly here. Clearing it first would open a window in which an
         * edge arriving before the CCR3 read is lost with no trace. */
        soft_uart_edge_isr();
    }

    if (__HAL_TIM_GET_FLAG(&htim4, TIM_FLAG_CC4) &&
        __HAL_TIM_GET_IT_SOURCE(&htim4, TIM_IT_CC4)) {
        __HAL_TIM_CLEAR_FLAG(&htim4, TIM_FLAG_CC4);
        soft_uart_timeout_isr();
    }
}
