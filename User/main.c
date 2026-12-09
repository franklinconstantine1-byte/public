/**
 * ============================================================
 * RGB 硬件诊断固件 —— 纯寄存器版
 * ============================================================
 *
 * 【用途】用来判定"灯不亮"到底是程序问题还是硬件问题。
 *         上电后的现象是设计好用来做判断的：
 *
 *   阶段 1（0~3 秒）：三色全亮（白）  → 只要 LED 存在且供电正常，一定看得见
 *   阶段 2（3 秒后）  ：红 2s → 灭 0.5s → 绿 2s → 灭 0.5s
 *                       → 蓝 2s → 灭 0.5s → 白 2s → 灭 1s，反复循环
 *
 * 【怎么判断】
 *   连阶段 1 的白光都看不到 → LED 没焊 / 3V3 没电 / 限流电阻没焊 / 极性贴反
 *                              （程序已经在拉低三个 IO，不亮就跟代码无关）
 *   白光亮、但某个单色不亮   → 那一路 LED 或电阻有问题
 *   全部正常                 → 硬件没问题，换回七色程序即可
 *
 * 【硬件连接】野火指南者板载 RGB 全彩 LED（原理图 D3, RGBLED_5MM）
 *   共阳极：公共端接 3V3，所以 IO 输出低电平 = 该颜色点亮
 *     PB5 -- R26(470R) --> 红 R
 *     PB0 -- R24(330R) --> 绿 G
 *     PB1 -- R44(100R) --> 蓝 B
 *
 * 【GPIO 寄存器】
 *   RCC->APB2ENR  bit3 (IOPBEN) = 1  开 GPIOB 时钟
 *   GPIOB->CRL    PB0[3:0] PB1[7:4] PB5[23:20] 各写 0x3
 *                 → CNF=00(通用推挽输出) + MODE=11(50MHz)
 *   GPIOB->BRR    对应位写 1 → 输出低 → 点亮
 *   GPIOB->BSRR   低 16 位对应位写 1 → 输出高 → 熄灭
 *
 * 【前提】SystemInit() 已把 HCLK 配到 72MHz
 */
#include "stm32f10x.h"     /* 唯一头文件：只提供寄存器定义 */

#define CYCLES_PER_MS  72000u          /* 72MHz 下 1ms 的周期数 */

/* ---------- 引脚位（对应 GPIO 端口输出寄存器的位号）---------- */
#define LED_R_PIN   (1u << 5)          /* PB5 红 */
#define LED_G_PIN   (1u << 0)          /* PB0 绿 */
#define LED_B_PIN   (1u << 1)          /* PB1 蓝 */
#define LED_MASK    (LED_R_PIN | LED_G_PIN | LED_B_PIN)   /* 0x23 */

/* ---------- 毫秒延时：直接操作 SysTick 寄存器 ---------- */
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

/* ---------- 设置颜色 ----------
 * on_mask 中为 1 的位 → 输出低 → 点亮；其余位 → 输出高 → 熄灭
 */
#define SET_COLOR(on_mask) do {                              \
    GPIOB->BRR  = ((on_mask) & LED_MASK);                    \
    GPIOB->BSRR = ((~(on_mask)) & LED_MASK);                 \
} while (0)

#define COLOR_RED()     SET_COLOR(LED_R_PIN)
#define COLOR_GREEN()   SET_COLOR(LED_G_PIN)
#define COLOR_BLUE()    SET_COLOR(LED_B_PIN)
#define COLOR_WHITE()   SET_COLOR(LED_R_PIN | LED_G_PIN | LED_B_PIN)
#define COLOR_OFF()     SET_COLOR(0u)

#define STEP_MS   2000u    /* 单色保持 2 秒，足够用眼睛确认 */
#define GAP_MS     500u    /* 单色之间的熄灭间隔 */

int main(void)
{
    /* 1. 开 GPIOB 时钟：RCC->APB2ENR bit3 = IOPBEN */
    RCC->APB2ENR |= (1u << 3);

    /* 2. 配置 PB0 / PB1 / PB5 为推挽输出 50MHz
     *    先清 4 位再写 0x3，避免破坏同寄存器其它引脚的配置
     */
    GPIOB->CRL &= ~((0xFu << 0) | (0xFu << 4) | (0xFu << 20));
    GPIOB->CRL |=  ((0x3u << 0) | (0x3u << 4) | (0x3u << 20));

    /* 3. 阶段 1：上电立刻三色全亮 3 秒
     *    这一步是"硬件是否存在"的判定点：看不见光就不用再看后面了
     */
    COLOR_WHITE();
    DELAY(3000u);

    /* 4. 阶段 2：单色慢速轮换，判断每一路是否独立正常 */
    while (1)
    {
        COLOR_OFF();    DELAY(GAP_MS);
        COLOR_RED();    DELAY(STEP_MS);
        COLOR_OFF();    DELAY(GAP_MS);
        COLOR_GREEN();  DELAY(STEP_MS);
        COLOR_OFF();    DELAY(GAP_MS);
        COLOR_BLUE();   DELAY(STEP_MS);
        COLOR_OFF();    DELAY(GAP_MS);
        COLOR_WHITE();  DELAY(STEP_MS);
    }
}
