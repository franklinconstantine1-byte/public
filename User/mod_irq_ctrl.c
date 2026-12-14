#include "mod_irq_ctrl.h"
#include "bsp.h"
#include "mod_led.h"
#include "mod_sos.h"

/* =========================================================================
 * mod_irq_ctrl.c  外部中断事件的消抖与分发（控灯 + 控蜂鸣器）
 *
 * 分层链路：
 *   bsp.c          EXTI 中断向量，只投递事件位，不做业务
 *   本文件         消抖 + 决策（不碰 GPIO、不原地等待）
 *   mod_led.c      LED 输出（含与七色闪烁的占用仲裁）
 *   mod_sos.c      蜂鸣器输出（SOS 节奏状态机）
 *
 * 两路输出各占一组独立硬件：LED = PB0/PB1/PB5，蜂鸣器 = PA8。
 * 因此 K1 控灯与 K2 控蜂鸣器可以同时生效、随时启停，互不干扰。
 * ========================================================================= */

/* 8 步循环 = 7 种颜色 + 1 个熄灭态，用宏表达避免散落的魔法数字 */
#define IRQ_CTRL_LED_STEPS  (MOD_LED_COLOR_COUNT + 1u)

typedef struct
{
    uint32_t lastMs;        /* 上次确认动作的时刻，用于软件消抖 */
} IrqKeyCtx_t;

static IrqKeyCtx_t  s_k1;
static IrqKeyCtx_t  s_k2;
static unsigned char s_ledStep;  /* 0..6 = 颜色下标，7 = 熄灭 */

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

void MOD_IrqCtrl_Init(void)
{
    uint32_t now = BSP_GetTick();

    /* 初始化成"足够早"，保证上电后第一次按键不会被误判为抖动 */
    s_k1.lastMs = now - (uint32_t)DEBOUNCE_MS;
    s_k2.lastMs = now - (uint32_t)DEBOUNCE_MS;
    s_ledStep   = 0u;

    BSP_KeyIrq_Init();       /* 硬件层：AFIO / EXTI / NVIC */

    /* 上电安全状态：两路都归还给各自的模块，不残留输出 */
    MOD_LED_ManualOff();     /* 灭灯，并归还 LED 控制权 */
    MOD_SOS_Stop();          /* 静音，SOS 状态机复位 */
}

void MOD_IrqCtrl_Task(void)
{
    unsigned char evt = BSP_KeyIrq_FetchEvents();

    /* 两个 if 而不是 else if：同一轮里 K1 / K2 的事件都能被处理，
     * 一路的动作不会把另一路的事件吞掉。 */
    if ((evt & BSP_KEYIRQ_EVT_K1) != 0u &&
        IrqKeyConfirmed(&s_k1, BSP_Key1_IsPressed) != 0u)
    {
        if (s_ledStep < MOD_LED_COLOR_COUNT)
        {
            MOD_LED_ManualSet(s_ledStep);   /* 静态色，闪烁自动让出 */
        }
        else
        {
            MOD_LED_ManualOff();            /* 第 8 步熄灭并归还控制权 */
        }

        s_ledStep++;
        if (s_ledStep >= IRQ_CTRL_LED_STEPS)
        {
            s_ledStep = 0u;                 /* 回到红，循环 */
        }
    }

    if ((evt & BSP_KEYIRQ_EVT_K2) != 0u &&
        IrqKeyConfirmed(&s_k2, BSP_Key2_IsPressed) != 0u)
    {
        /* 蜂鸣器交给 mod_sos 独占：按一次开、再按一次关。
         * 本模块不直接写 PA8，避免和 SOS 状态机抢硬件。 */
        if (MOD_SOS_IsRunning() != 0u)
        {
            MOD_SOS_Stop();
        }
        else
        {
            MOD_SOS_Start();
        }
    }
}
