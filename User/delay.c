#include "delay.h"

static uint32_t fac_us = 0;   // 1 us 对应的 SysTick 计数值
static uint32_t fac_ms = 0;   // 1 ms 对应的 SysTick 计数值

// SysTick 的 LOAD 是 24 位寄存器，单次装载上限为 0x00FFFFFF
#define SYSTICK_MAX_LOAD  0x00FFFFFFUL

// 延时初始化：SysTick 时钟源选择 HCLK
void Delay_Init(void)
{
    // SystemCoreClock 由启动文件中的 SystemInit() 设置（标准库默认为 72MHz）。
    // 按实际 SystemCoreClock 计算，系统时钟改变时延时依然准确。
    SysTick_CLKSourceConfig(SysTick_CLKSource_HCLK);
    fac_us = SystemCoreClock / 1000000UL;
    fac_ms = fac_us * 1000UL;
}

// 装载 ticks 并等待 SysTick 递减到 0
static void SysTick_Wait(uint32_t ticks)
{
    uint32_t temp;

    SysTick->LOAD = ticks;
    SysTick->VAL  = 0x00;
    SysTick->CTRL |= SysTick_CTRL_ENABLE_Msk;
    do
    {
        temp = SysTick->CTRL;
    } while ((temp & SysTick_CTRL_ENABLE_Msk) &&
             !(temp & SysTick_CTRL_COUNTFLAG_Msk));
    SysTick->CTRL &= ~SysTick_CTRL_ENABLE_Msk;
    SysTick->VAL  = 0x00;
}

// 毫秒延时：自动分段，避免 LOAD 超出 24 位
void Delay_Ms(uint32_t ms)
{
    uint32_t max_ms;

    if ((fac_ms == 0) || (ms == 0))
    {
        return;               // 未调用 Delay_Init() 或无效参数，直接返回
    }

    max_ms = SYSTICK_MAX_LOAD / fac_ms;   // 72MHz 时为 233ms
    while (ms >= max_ms)
    {
        SysTick_Wait(max_ms * fac_ms);
        ms -= max_ms;
    }
    if (ms != 0)
    {
        SysTick_Wait(ms * fac_ms);
    }
}

// 微秒延时：同样自动分段
void Delay_Us(uint32_t us)
{
    uint32_t max_us;

    if ((fac_us == 0) || (us == 0))
    {
        return;
    }

    max_us = SYSTICK_MAX_LOAD / fac_us;   // 72MHz 时约 233016us
    while (us >= max_us)
    {
        SysTick_Wait(max_us * fac_us);
        us -= max_us;
    }
    if (us != 0)
    {
        SysTick_Wait(us * fac_us);
    }
}
