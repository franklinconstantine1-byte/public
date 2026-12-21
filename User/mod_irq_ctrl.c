#include "mod_irq_ctrl.h"
#include "bsp.h"
#include "mod_led.h"
#include "mod_sos.h"
#include "mod_display.h"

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

#define K1_HOLD_MS 800u
static uint32_t s_k1Start, s_releasedAt;
static uint8_t s_tracking, s_held, s_releasing, s_confirmed;

/* 仅由 EXTI 上升沿启动跟踪，随后每 10ms 检查电平。长按只上报一次。
 * 按下和松开都要稳定 20ms。无符号差值支持系统 tick 回绕。 */
static uint8_t K1_ShortPress(uint8_t edge)
{
    uint32_t now = BSP_GetTick();
    uint8_t down = BSP_Key1_IsPressed();
    if (!s_tracking)
    {
        if (!edge || !down) { return 0u; }
        s_tracking = 1u;
        s_held = s_releasing = s_confirmed = 0u;
        s_k1Start = now;
    }
    if (down)
    {
        s_releasing = 0u;
        if (now - s_k1Start >= DEBOUNCE_MS) { s_confirmed = 1u; }
        if (!s_held && now - s_k1Start >= K1_HOLD_MS)
        {
            s_held = 1u;
            MOD_Display_Toggle();
        }
    }
    else if (!s_confirmed)
    {
        s_tracking = 0u;
    }
    else if (!s_releasing)
    {
        s_releasedAt = now;
        s_releasing = 1u;
    }
    else if (now - s_releasedAt >= DEBOUNCE_MS)
    {
        s_tracking = 0u;
        if (!s_held && s_releasedAt - s_k1Start >= K1_HOLD_MS)
        {
            MOD_Display_Toggle();
            return 0u;
        }
        return (uint8_t)!s_held;
    }
    return 0u;
}

static IrqKeyCtx_t  s_k2;
static unsigned char s_ledStep;  /* 0..6 = 颜色下标，7 = 熄灭 */
#if APP_MQTT
#include "mod_mqtt.h"
#include "FreeRTOS.h"
#include "task.h"
static volatile uint8_t s_color;
uint8_t MOD_IrqCtrl_LED(void) { return s_color; }
void MOD_IrqCtrl_SetLED(uint8_t n)
{
    if(n>7u) return;
    taskENTER_CRITICAL();
    if(n) MOD_LED_ManualSet((unsigned char)(n-1u));
    else MOD_LED_ManualOff();
    s_color=n;
    s_ledStep=n;
    taskEXIT_CRITICAL();
}
#endif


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
    s_tracking = 0u;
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
    if (K1_ShortPress((uint8_t)(evt & BSP_KEYIRQ_EVT_K1)))
    {
        if (s_ledStep < MOD_LED_COLOR_COUNT)
        {
            MOD_LED_ManualSet(s_ledStep);   /* 静态色，闪烁自动让出 */
        }
        else
        {
            MOD_LED_ManualOff();            /* 第 8 步熄灭并归还控制权 */
        }

#if APP_MQTT
        s_color=(uint8_t)((s_ledStep+1u)%IRQ_CTRL_LED_STEPS);
#endif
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
