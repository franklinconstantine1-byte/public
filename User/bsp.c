#include "bsp.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_exti.h"
#include "stm32f10x_usart.h"
#include "misc.h"

/* =========================================================================
 * bsp.c  硬件抽象层实现（唯一直接使用标准库函数的地方）
 *
 * 注意：SysTick_Handler / EXTIx_IRQHandler / USART1_IRQHandler 都定义在本文件。
 * 若 Keil 工程的 USER 组里还加入了 stm32f10x_it.c，请把该文件中的同名空
 * 函数删掉或把该文件移出工程，否则会重复定义。
 * ========================================================================= */

static volatile uint32_t g_ms = 0u;

/* 外部中断投递的事件位：只在中断里置位，主循环里原子取走。
 * volatile 保证编译器不把主循环的读优化成寄存器缓存。 */
static volatile unsigned char g_keyirq_evt = 0u;

/* SysTick 1ms 中断：启动时基，所有模块共用这一个时间源 */
void SysTick_Handler(void)
{
    g_ms++;
}

uint32_t BSP_GetTick(void)
{
    return g_ms;
}

unsigned char BSP_TimeReached(uint32_t t)
{
    return ((uint32_t)(g_ms - t) < 0x80000000u) ? 1u : 0u;
}

void BSP_LED_SetColor(uint16_t onMask)
{
    /* 共阳极：点亮位拉低，其余位拉高熄灭。
     * 若 LED_ACTIVE_LEVEL 改成 1（共阴），极性自动反转。 */
#if (LED_ACTIVE_LEVEL == 0u)
    GPIO_ResetBits(LED_PORT, (uint16_t)(onMask & LED_MASK));
    GPIO_SetBits(LED_PORT, (uint16_t)((~onMask) & LED_MASK));
#else
    GPIO_SetBits(LED_PORT, (uint16_t)(onMask & LED_MASK));
    GPIO_ResetBits(LED_PORT, (uint16_t)((~onMask) & LED_MASK));
#endif
}

void BSP_LED_AllOff(void)
{
    BSP_LED_SetColor(0u);
}

void BSP_BeepOn(void)
{
#if (BEEP_ACTIVE_LEVEL == 1u)
    GPIO_SetBits(BEEP_PORT, BEEP_PIN);
#else
    GPIO_ResetBits(BEEP_PORT, BEEP_PIN);
#endif
}

void BSP_BeepOff(void)
{
#if (BEEP_ACTIVE_LEVEL == 1u)
    GPIO_ResetBits(BEEP_PORT, BEEP_PIN);
#else
    GPIO_SetBits(BEEP_PORT, BEEP_PIN);
#endif
}

unsigned char BSP_Key1_IsPressed(void)
{
    return (GPIO_ReadInputDataBit(KEY1_PORT, KEY1_PIN) == (uint8_t)KEY_PRESSED_LEVEL) ? 1u : 0u;
}

unsigned char BSP_Key2_IsPressed(void)
{
    return (GPIO_ReadInputDataBit(KEY2_PORT, KEY2_PIN) == (uint8_t)KEY_PRESSED_LEVEL) ? 1u : 0u;
}

void BSP_Init(void)
{
    GPIO_InitTypeDef gpio;

    /* 1. 开 GPIOA / GPIOB / GPIOC 时钟 */
    RCC_APB2PeriphClockCmd(APP_GPIO_RCC, ENABLE);

    /* 2. K1 / K2：浮空输入（外部 4.7K 下拉保证未按下为低） */
    gpio.GPIO_Pin   = KEY1_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(KEY1_PORT, &gpio);

    gpio.GPIO_Pin   = KEY2_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_IN_FLOATING;
    GPIO_Init(KEY2_PORT, &gpio);

    /* 3. PA8 推挽输出（蜂鸣器） */
    gpio.GPIO_Pin  = BEEP_PIN;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(BEEP_PORT, &gpio);

    /* 4. PB0 / PB1 / PB5 推挽输出（RGB LED） */
    gpio.GPIO_Pin  = LED_MASK;
    gpio.GPIO_Mode = GPIO_Mode_Out_PP;
    GPIO_Init(LED_PORT, &gpio);

    /* 5. 上电安全状态：LED 全灭、蜂鸣器静音 */
    BSP_LED_AllOff();
    BSP_BeepOff();

    /* 6. SysTick 1ms 中断：72000000 / 1000 = 72000 个 HCLK 周期 */
    SysTick_Config(SystemCoreClock / TICK_HZ);
}

/* =========================================================================
 * 外部中断按键的硬件层部分
 *   - 初始化 AFIO / EXTI / NVIC（芯片相关配置集中在这里）
 *   - 中断服务程序极短：判标志 -> 清标志 -> 置事件位，绝不延时、不做业务
 *   - 主循环通过 BSP_KeyIrq_FetchEvents() 一次性取走事件
 * ========================================================================= */

void BSP_KeyIrq_Init(void)
{
    EXTI_InitTypeDef exti;
    NVIC_InitTypeDef nvic;

    /* AFIO 时钟是 EXTI 引脚映射的前提，原 BSP_Init 只开了 GPIO 时钟 */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_AFIO, ENABLE);

    GPIO_EXTILineConfig(KEYIRQ1_PORT_SRC, KEYIRQ1_PIN_SRC);
    GPIO_EXTILineConfig(KEYIRQ2_PORT_SRC, KEYIRQ2_PIN_SRC);

    exti.EXTI_Mode    = EXTI_Mode_Interrupt;
    exti.EXTI_Trigger = EXTI_Trigger_Rising;   /* 按下为高电平 */
    exti.EXTI_LineCmd = ENABLE;

    exti.EXTI_Line = KEYIRQ1_LINE;
    EXTI_Init(&exti);
    exti.EXTI_Line = KEYIRQ2_LINE;
    EXTI_Init(&exti);

    nvic.NVIC_IRQChannelPreemptionPriority = KEYIRQ_NVIC_PREEMPTION;
    nvic.NVIC_IRQChannelSubPriority        = KEYIRQ_NVIC_SUB;
    nvic.NVIC_IRQChannelCmd                = ENABLE;

    nvic.NVIC_IRQChannel = KEYIRQ1_IRQn;
    NVIC_Init(&nvic);
    nvic.NVIC_IRQChannel = KEYIRQ2_IRQn;
    NVIC_Init(&nvic);
}

unsigned char BSP_KeyIrq_FetchEvents(void)
{
    unsigned char e;

    /* 关中断只是为了"取走 + 清零"这一小段原子性，不占用 CPU 时间 */
    __disable_irq();
    e = g_keyirq_evt;
    g_keyirq_evt = 0u;
    __enable_irq();
    return e;
}

void EXTI0_IRQHandler(void)
{
    if (EXTI_GetITStatus(KEYIRQ1_LINE) != RESET)
    {
        EXTI_ClearITPendingBit(KEYIRQ1_LINE);
        g_keyirq_evt |= BSP_KEYIRQ_EVT_K1;
    }
}

void EXTI15_10_IRQHandler(void)
{
    if (EXTI_GetITStatus(KEYIRQ2_LINE) != RESET)
    {
        EXTI_ClearITPendingBit(KEYIRQ2_LINE);
        g_keyirq_evt |= BSP_KEYIRQ_EVT_K2;
    }
}

/* =========================================================================
 * 串口 USART1 的硬件层部分（回响实验）
 *   - 初始化 GPIO / USART / NVIC，配置集中在 app_config.h
 *   - RXNE 中断：只读 DR 并入接收环形缓冲，绝不在这里做业务
 *   - TXE 中断：从发送环形缓冲取一个字节写 DR，队空就关掉 TXE 中断
 *   - 主循环通过 TryGet / TryPut 与中断交换数据，两边都不原地等待
 * 收、发各一个环形缓冲，单生产者 / 单消费者，无需互斥锁；
 * 缓冲满时丢弃新字节：宁可丢一个字节，也绝不让中断卡住。
 * 换串口时，把下面的 USART1_IRQHandler 改成对应的 XXX_IRQHandler。
 * ========================================================================= */

typedef struct
{
    volatile unsigned char  buf[UART_ECHO_BUF_SIZE];
    volatile unsigned short head;   /* 写入端 */
    volatile unsigned short tail;   /* 读出端 */
} UartRing_t;

static UartRing_t s_uartRx;
static UartRing_t s_uartTx;

static unsigned short RingNext(unsigned short i)
{
    i++;
    if (i >= (unsigned short)UART_ECHO_BUF_SIZE)
    {
        i = 0u;
    }
    return i;
}

static unsigned char RingPush(UartRing_t *r, unsigned char ch)
{
    unsigned short next = RingNext(r->head);

    if (next == r->tail)        /* 满 */
    {
        return 0u;
    }
    r->buf[r->head] = ch;
    r->head = next;
    return 1u;
}

static unsigned char RingPop(UartRing_t *r, unsigned char *ch)
{
    if (r->tail == r->head)     /* 空 */
    {
        return 0u;
    }
    *ch = r->buf[r->tail];
    r->tail = RingNext(r->tail);
    return 1u;
}

void BSP_USART_Init(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef uart;
    NVIC_InitTypeDef  nvic;

    s_uartRx.head = 0u;
    s_uartRx.tail = 0u;
    s_uartTx.head = 0u;
    s_uartTx.tail = 0u;

    RCC_APB2PeriphClockCmd((uint32_t)(UART_ECHO_GPIO_RCC | UART_ECHO_USART_RCC), ENABLE);

    /* PA9 = USART1_TX：复用推挽输出 */
    gpio.GPIO_Pin   = UART_ECHO_TX_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(UART_ECHO_GPIO_PORT, &gpio);

    /* PA10 = USART1_RX：浮空输入（板载电平转换已保证空闲电平） */
    gpio.GPIO_Pin  = UART_ECHO_RX_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(UART_ECHO_GPIO_PORT, &gpio);

    uart.USART_BaudRate            = UART_ECHO_BAUDRATE;
    uart.USART_WordLength          = USART_WordLength_8b;
    uart.USART_StopBits            = USART_StopBits_1;
    uart.USART_Parity              = USART_Parity_No;
    uart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    uart.USART_Mode                = (uint16_t)(USART_Mode_Rx | USART_Mode_Tx);
    USART_Init(UART_ECHO_PORT, &uart);

    nvic.NVIC_IRQChannel                    = UART_ECHO_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = UART_ECHO_NVIC_PREEMPTION;
    nvic.NVIC_IRQChannelSubPriority        = UART_ECHO_NVIC_SUB;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    USART_ITConfig(UART_ECHO_PORT, USART_IT_RXNE, ENABLE);
    USART_Cmd(UART_ECHO_PORT, ENABLE);
}

unsigned char BSP_USART_TryGetChar(unsigned char *ch)
{
    unsigned char ok;

    __disable_irq();
    ok = RingPop(&s_uartRx, ch);
    __enable_irq();
    return ok;
}

unsigned char BSP_USART_TryPutChar(unsigned char ch)
{
    unsigned char ok;

    __disable_irq();
    ok = RingPush(&s_uartTx, ch);
    __enable_irq();
    if (ok != 0u)
    {
        /* 每次入队都重新打开 TXE 中断：队空时中断会把自己关掉，
         * 下一批数据到达必须再打开，否则字节会永远卡在缓冲里。 */
        USART_ITConfig(UART_ECHO_PORT, USART_IT_TXE, ENABLE);
    }
    return ok;
}

void USART1_IRQHandler(void)
{
    unsigned char ch;

    if (USART_GetITStatus(UART_ECHO_PORT, USART_IT_RXNE) != RESET)
    {
        /* 读 DR 会自动清 RXNE 标志，不需要手动清 */
        ch = (unsigned char)USART_ReceiveData(UART_ECHO_PORT);
        (void)RingPush(&s_uartRx, ch);
    }

    if (USART_GetITStatus(UART_ECHO_PORT, USART_IT_TXE) != RESET)
    {
        if (RingPop(&s_uartTx, &ch) != 0u)
        {
            USART_SendData(UART_ECHO_PORT, (uint16_t)ch);
        }
        else
        {
            USART_ITConfig(UART_ECHO_PORT, USART_IT_TXE, DISABLE);
        }
    }
}
