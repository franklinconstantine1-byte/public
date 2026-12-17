#include "bsp.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_exti.h"
#include "misc.h"

#include "FreeRTOS.h"
#include "task.h"

/* =========================================================================
 * bsp.c  硬件抽象层实现（唯一直接使用标准库函数的地方）
 *
 * 注意：EXTI0_IRQHandler / EXTI15_10_IRQHandler 定义在本文件。
 * SysTick_Handler 已由 FreeRTOS 接管（见 FreeRTOSConfig.h 里把
 * xPortSysTickHandler 映射到 SysTick_Handler），本文件不再定义。
 * 若 Keil 工程的 USER 组里还加入了 stm32f10x_it.c，请把该文件中的同名空
 * 函数删掉或把该文件移出工程，否则会重复定义。
 * ========================================================================= */

/* 外部中断投递的事件位：只在中断里置位，主循环里原子取走。
 * volatile 保证编译器不把主循环的读优化成寄存器缓存。 */
static volatile unsigned char g_keyirq_evt = 0u;

/* 时基由 FreeRTOS 提供：1ms 心跳（configTICK_RATE_HZ=1000）。
 * BSP_GetTick 直接返回内核 tick 计数，与原 SysTick 1ms 时基语义一致。 */
uint32_t BSP_GetTick(void)
{
    return (uint32_t)xTaskGetTickCount();
}

unsigned char BSP_TimeReached(uint32_t t)
{
    return ((uint32_t)(xTaskGetTickCount() - t) < 0x80000000u) ? 1u : 0u;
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

    /* FreeRTOS Cortex-M3：全部 4 位用于抢占，必须先于各外设的 NVIC_Init。 */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);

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

    /* SysTick 在 vTaskStartScheduler() 中配置。 */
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
    uint32_t pm;

    /* "取走 + 清零"这一段要原子：先记住当前中断开关状态，
     * 结束时原样恢复，避免无条件 __enable_irq() 把外层已关的中断偷偷打开。 */
    pm = __get_PRIMASK();
    __disable_irq();
    e = g_keyirq_evt;
    g_keyirq_evt = 0u;
    __set_PRIMASK(pm);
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
