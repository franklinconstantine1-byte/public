#include "bsp_uart.h"
#include "ringbuf.h"
#include "app_config.h"

#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_usart.h"
#include "misc.h"
#include "FreeRTOS.h"
#include "task.h"

/* =========================================================================
 * bsp_uart.c  USART1 串口硬件层实现
 *
 * 职责边界（与 bsp.c 对按键 / LED / 蜂鸣器的分层一致）：
 *   - 本文件只做"寄存器级搬运"：初始化、收发缓冲、USART1_IRQHandler。
 *   - 回显"收到什么就发回什么"的业务逻辑在 mod_echo.c，不在这里。
 *   - 收、发各一个 RingBuf 实例；中断只 push / pop，绝不原地等待。
 *
 * 中断结构：
 *   - RXNE 中断：把收到的字节放进接收队列。
 *   - TXE 中断：从发送队列取字节写 DR；队列空时自动关闭 TXE 中断，
 *     待下一批数据入队后由 BSP_Uart1_Write 重新打开。
 *   - 错误处理：入口对 SR / CR1 各取一次快照，先判 ORE / FE / NE / PE，
 *     读 DR 清标志并丢弃，绝不回显陈旧字节，同时累计错误计数供调试。
 * ========================================================================= */

static RingBuf_t s_rx;
static RingBuf_t s_tx;

/* 调试计数：丢包 / 错误统计，Watch 窗口可见 */
static volatile uint32_t s_rx_dropped = 0u;
static volatile uint32_t s_tx_dropped = 0u;
static volatile uint32_t s_rx_errors  = 0u;

void BSP_Uart1_Init(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef uart;
    NVIC_InitTypeDef  nvic;

    RingBuf_Reset(&s_rx);
    RingBuf_Reset(&s_tx);
    s_rx_dropped = 0u;
    s_tx_dropped = 0u;
    s_rx_errors  = 0u;

    RCC_APB2PeriphClockCmd((uint32_t)(UART1_GPIO_RCC | RCC_APB2Periph_USART1), ENABLE);

    /* PA9 = USART1_TX：复用推挽输出 */
    gpio.GPIO_Pin   = UART1_TX_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(UART1_GPIO_PORT, &gpio);

    /* PA10 = USART1_RX：浮空输入 */
    gpio.GPIO_Pin  = UART1_RX_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(UART1_GPIO_PORT, &gpio);

    uart.USART_BaudRate            = UART1_BAUDRATE;
    uart.USART_WordLength          = USART_WordLength_8b;
    uart.USART_StopBits            = USART_StopBits_1;
    uart.USART_Parity              = USART_Parity_No;
    uart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    uart.USART_Mode                = (uint16_t)(USART_Mode_Rx | USART_Mode_Tx);
    USART_Init(USART1, &uart);

    nvic.NVIC_IRQChannel                    = USART1_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = UART1_NVIC_PREEMPTION;
    nvic.NVIC_IRQChannelSubPriority        = UART1_NVIC_SUB;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);   /* 只开接收中断 */
    USART_Cmd(USART1, ENABLE);
}

unsigned char BSP_Uart1_TryRead(uint8_t *byte)
{
    return RingBuf_Pop(&s_rx, byte);
}

void BSP_Uart1_Write(uint8_t byte)
{
    /* 回显和温湿度任务共用单生产者队列，保护一次入队及 TXE 唤醒。
     * BASEPRI 不屏蔽优先级 2 的 DHT11 捕获中断。 */
    taskENTER_CRITICAL();
    if (RingBuf_Push(&s_tx, byte) == 0u)
    {
        s_tx_dropped++;
    }
    else
    {
        USART_ITConfig(USART1, USART_IT_TXE, ENABLE);
    }
    taskEXIT_CRITICAL();
}

/* 只供 USART1_IRQHandler 调用的接收投递，收为文件内 static，不进公共头 */
static unsigned char Uart1_PushRx(uint8_t byte)
{
    if (RingBuf_Push(&s_rx, byte) == 0u)
    {
        s_rx_dropped++;               /* 接收队列满：丢弃并计数 */
        return 0u;
    }
    return 1u;
}

uint32_t BSP_Uart1_GetRxDropped(void)
{
    return s_rx_dropped;
}

uint32_t BSP_Uart1_GetTxDropped(void)
{
    return s_tx_dropped;
}

uint32_t BSP_Uart1_GetRxErrors(void)
{
    return s_rx_errors;
}

/* ---------------- USART1 中断：只搬运数据、清错误，不做业务、不等待 ----------------
 * 入口对 SR、CR1 各取一次快照，后续判断一律基于这份快照，避免多次读 SR
 * 混用不同时刻的状态（例如刚判完 FE 又来了带 FE 的数据，导致漏计错误）。
 * 快照之后新到的数据 / 错误留给下一次中断。 */
void USART1_IRQHandler(void)
{
    uint32_t sr  = USART1->SR;
    uint32_t cr1 = USART1->CR1;
    uint8_t  byte;

    /* 先按同一份 SR 判错误：ORE / FE / NE / PE 任一置位都要清，
     * 否则会一直中断或回显陈旧字节。读 DR 即清这些标志并丢弃坏字节。 */
    if ((sr & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) != 0u)
    {
        (void)USART1->DR;             /* 接收路径至多读这一次，丢弃坏字节 */
        s_rx_errors++;
    }
    else if ((sr & USART_SR_RXNE) != 0u && (cr1 & USART_CR1_RXNEIE) != 0u)
    {
        /* 读 DR 自动清 RXNE；先截成 uint8_t 只取低 8 位，字节按位不变 */
        byte = (uint8_t)USART1->DR;
        (void)Uart1_PushRx(byte);
    }

    /* 发送独立处理：TXE 使能且标志置位才发，队列空则关 TXE 中断 */
    if ((sr & USART_SR_TXE) != 0u && (cr1 & USART_CR1_TXEIE) != 0u)
    {
        if (RingBuf_Pop(&s_tx, &byte) != 0u)
        {
            USART1->DR = (uint16_t)byte;
        }
        else
        {
            USART1->CR1 &= ~USART_CR1_TXEIE;   /* 队列空，关 TXE 中断 */
        }
    }
}
