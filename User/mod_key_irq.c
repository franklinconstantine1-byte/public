#include "mod_key_irq.h"
#include "bsp.h"
#include "mod_led.h"

/* =========================================================================
 * mod_key_irq.c  外部中断事件的消抖与分发
 *
 * 分层位置：bsp.c（中断向量 / 事件投递） -> 本文件（消抖 + 决策）
 *                                      -> mod_led.c（LED 输出）
 * 中断里不做任何耗时操作，Task 里也不原地等待，因此不会打断别的模块。
 * ========================================================================= */

typedef struct
{
    uint32_t lastMs;        /* 上次确认动作的时刻，用于软件消抖 */
} IrqKeyCtx_t;

static IrqKeyCtx_t  s_k1;
static IrqKeyCtx_t  s_k2;
static unsigned char s_color;   /* 当前静态色下标 0..MOD_LED_COLOR_COUNT-1 */

/* 中断只说明"某条线上有边沿"，是否算一次有效按键还要复核：
 *   1) 引脚现在确实仍处于按下状态（滤掉尖峰 / 弹起后的伪中断）
 *   2) 距上次确认已超过 DEBOUNCE_MS（滤掉一次按下的多次抖动沿）
 * 时间戳用 SysTick 时基，无符号回绕安全，和 BSP_TimeReached 同一思路。 */
static unsigned char IrqKeyConfirmed(IrqKeyCtx_t *k, unsigned char (*read)(void))
{
    uint32_t now;

    if (read() == 0u)
    {
        return 0u;
    }
    now = BSP_GetTick();
    if ((uint32_t)(now - k->lastMs) < (uint32_t)DEBOUNCE_MS)
    {
        return 0u;
    }
    k->lastMs = now;
    return 1u;
}

void MOD_KeyIrq_Init(void)
{
    uint32_t now = BSP_GetTick();

    /* 初始化成"足够早"，保证上电后第一次按键不会被误判为抖动 */
    s_k1.lastMs = now - (uint32_t)DEBOUNCE_MS;
    s_k2.lastMs = now - (uint32_t)DEBOUNCE_MS;
    s_color     = 0u;

    BSP_KeyIrq_Init();       /* 硬件层：AFIO / EXTI / NVIC */
    MOD_LED_ManualOff();     /* 上电安全状态：灭灯，并归还 LED 控制权 */
}

void MOD_KeyIrq_Task(void)
{
    unsigned char evt = BSP_KeyIrq_FetchEvents();

    /* 两个 if 而不是 else if：同一轮里两个按键的事件都能被处理 */
    if ((evt & BSP_KEYIRQ_EVT_K1) != 0u &&
        IrqKeyConfirmed(&s_k1, BSP_Key1_IsPressed) != 0u)
    {
        MOD_LED_ManualSet(s_color);      /* 先显示当前色，再指向下一种 */
        s_color++;
        if (s_color >= MOD_LED_COLOR_COUNT)
        {
            s_color = 0u;
        }
    }

    if ((evt & BSP_KEYIRQ_EVT_K2) != 0u &&
        IrqKeyConfirmed(&s_k2, BSP_Key2_IsPressed) != 0u)
    {
        s_color = 0u;
        MOD_LED_ManualOff();
    }
}
