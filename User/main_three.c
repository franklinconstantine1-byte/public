/**
 * ============================================================
 * 蜂鸣器上电响三声 —— 纯寄存器版（独立演示程序）
 * ============================================================
 *
 * 【硬件】野火指南者：PA8 -> R19(1K) -> Q4(S8050, NPN) -> 蜂鸣器 -> 3V3
 *   PA8 输出高电平 -> NPN 导通 -> 蜂鸣器响
 *   PA8 输出低电平 -> NPN 截止 -> 蜂鸣器停
 *   蜂鸣器为有源型（内部自带振荡电路，通电即响，无需 PWM）
 *
 * 【现象】上电或按复位后：响 200ms、停 200ms，共 3 次（约 1.2 秒），
 *         之后永久静音；再听一遍请按复位键。
 *
 * 【GPIO 寄存器】
 *   RCC->APB2ENR  bit2 (IOPAEN) = 1   开 GPIOA 时钟
 *   GPIOA->CRH    PA8 对应 [3:0]，写 0x3 -> CNF=00 推挽 + MODE=11 50MHz
 *   GPIOA->BSRR   写 (1<<8) -> PA8 输出高 -> 响
 *   GPIOA->BRR    写 (1<<8) -> PA8 输出低 -> 停
 *
 * 【注意】本文件与工程中参与编译的 main.c 都是完整程序（各有一个 main），
 *         加入工程时已设为"不参与编译"，仅供查看与随时切换。
 */
#include "stm32f10x.h"     /* 唯一头文件：只提供寄存器定义 */

#define CYCLES_PER_MS  72000u        /* 72MHz 下 1ms 的 HCLK 周期数 */

/* 毫秒延时：SysTick 递减到 0 时 COUNTFLAG(bit16) 置位，读 CTRL 会自动清零 */
#define DELAY(ms) do {                                       \
    uint32_t _n;                                             \
    SysTick->CTRL = 0u;                                      \
    SysTick->LOAD = CYCLES_PER_MS - 1u;                      \
    SysTick->VAL  = 0u;                                      \
    SysTick->CTRL = (1u << 2) | 1u;                          \
    for (_n = 0u; _n < (ms); _n++) {                         \
        while ((SysTick->CTRL & (1u << 16)) == 0u) { }       \
    }                                                        \
    SysTick->CTRL = 0u;                                      \
} while (0)

#define BEEP_ON()    (GPIOA->BSRR = (1u << 8))   /* PA8 高 -> 响 */
#define BEEP_OFF()   (GPIOA->BRR  = (1u << 8))   /* PA8 低 -> 停 */

int main(void)
{
    unsigned char i;

    RCC->APB2ENR |= (1u << 2);          /* 1. 开 GPIOA 时钟 */
    GPIOA->CRH &= ~(0xFu << 0);         /* 2. 清 PA8 配置位 */
    GPIOA->CRH |=  (0x3u << 0);         /*    推挽输出 50MHz */
    BEEP_OFF();                         /* 3. 上电先静音 */

    for (i = 0u; i < 3u; i++)           /* 4. 响 3 次 */
    {
        BEEP_ON();
        DELAY(200u);
        BEEP_OFF();
        DELAY(200u);
    }

    while (1) { }                       /* 5. 停机，防跑飞 */
}
