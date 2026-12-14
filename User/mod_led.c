#include "mod_led.h"
#include "bsp.h"

/* =========================================================================
 * mod_led.c  七色闪烁状态机
 * ========================================================================= */

/* 颜色表放在模块内部：模块自治，外部只通过 Start / Stop 控制 */
static const uint16_t COLOR_TABLE[7] =
{
    LED_R_PIN,                                     /* 红 */
    LED_G_PIN,                                     /* 绿 */
    LED_B_PIN,                                     /* 蓝 */
    LED_R_PIN | LED_G_PIN,                         /* 黄 = 红 + 绿 */
    LED_G_PIN | LED_B_PIN,                         /* 青 = 绿 + 蓝 */
    LED_R_PIN | LED_B_PIN,                         /* 紫 = 红 + 蓝 */
    LED_R_PIN | LED_G_PIN | LED_B_PIN              /* 白 = 红 + 绿 + 蓝 */
};

typedef struct
{
    unsigned char run;
    unsigned char step;      /* 0..13：偶数显示颜色，奇数熄灭 */
    uint32_t      next;
} LedCtx_t;

/* static 上下文：别的模块拿不到，也不会误改 */
static LedCtx_t s_led;

/* LED 硬件占用仲裁：1 = 手动静态色接管，七色闪烁 Task 直接让出。
 * 同一时刻只允许一个"主人"写 LED，避免两个模块互相覆盖输出。 */
static unsigned char s_manual = 0u;

void MOD_LED_Init(void)
{
    s_led.run  = 0u;
    s_led.step = 0u;
    s_led.next = 0u;
    s_manual   = 0u;
    BSP_LED_AllOff();
}

void MOD_LED_Start(void)
{
    if (s_led.run != 0u)
    {
        return;                     /* 已在运行，重复调用无副作用 */
    }
    s_manual   = 0u;                /* 闪烁接管，手动静态色让位 */
    s_led.run  = 1u;
    s_led.step = 0u;
    s_led.next = BSP_GetTick();     /* 立即显示第一种颜色 */
}

void MOD_LED_Stop(void)
{
    if (s_led.run == 0u)
    {
        return;
    }
    s_led.run  = 0u;
    s_led.step = 0u;
    BSP_LED_AllOff();               /* 退出时归还硬件，不残留状态 */
}

unsigned char MOD_LED_IsRunning(void)
{
    return s_led.run;
}

void MOD_LED_Task(void)
{
    uint32_t now;

    if (s_manual != 0u)
    {
        return;                     /* 静态色由别的模块接管，本状态机彻底让出 */
    }
    if (s_led.run == 0u || !BSP_TimeReached(s_led.next))
    {
        return;                     /* 时间没到，立刻让出 CPU */
    }

    now = BSP_GetTick();

    if ((s_led.step & 1u) == 0u)
    {
        BSP_LED_SetColor(COLOR_TABLE[s_led.step >> 1]);
        s_led.next = now + LED_ON_MS;
    }
    else
    {
        BSP_LED_AllOff();
        s_led.next = now + LED_OFF_MS;
    }

    s_led.step++;
    if (s_led.step >= LED_STEPS)
    {
        s_led.step = 0u;
    }
}

void MOD_LED_ManualSet(unsigned char colorIndex)
{
    if (colorIndex >= MOD_LED_COLOR_COUNT)
    {
        colorIndex = 0u;
    }
    if (s_led.run != 0u)            /* 闪烁在运行：先让它退出并复位状态机 */
    {
        s_led.run  = 0u;
        s_led.step = 0u;
    }
    s_manual = 1u;
    BSP_LED_SetColor(COLOR_TABLE[colorIndex]);
}

void MOD_LED_ManualOff(void)
{
    s_manual = 0u;                  /* 归还控制权 */
    if (s_led.run != 0u)
    {
        s_led.run  = 0u;
        s_led.step = 0u;
    }
    BSP_LED_AllOff();
}
