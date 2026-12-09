/**
 * ============================================================
 * RGB 七色流水灯 —— 纯寄存器版
 * ============================================================
 *
 * 【硬件连接】野火指南者板载 RGB 全彩 LED（原理图 D3, RGBLED_5MM）
 *   共阳极：三个 LED 的公共端接 3V3
 *   PB5 -- R26(470R) --> 红色 R 阴极   （TIM3_CH2 / LED_R）
 *   PB0 -- R24(330R) --> 绿色 G 阴极   （TIM3_CH3 / LED_G）
 *   PB1 -- R44(100R) --> 蓝色 B 阴极   （TIM3_CH4 / LED_B）
 *   因为共阳极，IO 输出低电平时该颜色点亮，输出高电平时熄灭。
 *
 * 【七色原理】红绿蓝三原色组合：
 *   红=R   绿=G   蓝=B   黄=R+G   青=G+B   紫=R+B   白=R+G+B
 *
 * 【GPIO 寄存器配置说明】（本题要求）
 *   1. RCC->APB2ENR 的 bit3 (IOPBEN) 置 1  -> 开启 GPIOB 时钟
 *   2. GPIOB->CRL 配置模式（每引脚占 4 位）：
 *        PB0 -> CRL[3:0]   , PB1 -> CRL[7:4]  , PB5 -> CRL[23:20]
 *        MODE = 11 (输出模式, 最大速度 50MHz)
 *        CNF  = 00 (通用推挽输出)
 *        即每 4 位写 0x3 -> CNF=00 + MODE=11 = 0b0011
 *   3. GPIOB->BSRR 置位(输出高=灭), GPIOB->BRR 复位(输出低=亮)
 *
 * 【前提】SystemInit() 已把 HCLK 配成 72MHz
 */
#include "stm32f10x.h"     /* 唯一头文件：只提供寄存器定义 */

/* 72MHz 下 1ms = 72000 个 HCLK 周期 */
#define CYCLES_PER_MS  72000u

/* ---------- 引脚位定义（对应 GPIOB 的 ODR 位）---------- */
#define LED_R_PIN   (1u << 5)    /* PB5 红 */
#define LED_G_PIN   (1u << 0)    /* PB0 绿 */
#define LED_B_PIN   (1u << 1)    /* PB1 蓝 */
#define LED_MASK    (LED_R_PIN | LED_G_PIN | LED_B_PIN)   /* 0x23 */

/* ---------- 延时宏：纯寄存器操作 SysTick ---------- */
#define DELAY(ms) do {                                       \
    uint32_t _dly_n;                                         \
    SysTick->CTRL = 0u;                                      \
    SysTick->LOAD = CYCLES_PER_MS - 1u;                      \
    SysTick->VAL  = 0u;                                      \
    SysTick->CTRL = (1u << 2) | 1u;                          \
    for (_dly_n = 0u; _dly_n < (ms); _dly_n++) {             \
        while ((SysTick->CTRL & (1u << 16)) == 0u) { }       \
    }                                                        \
    SysTick->CTRL = 0u;                                      \
} while (0)

/* ---------- 设置颜色 ----------
 * on_mask: 要点亮的引脚组合（共阳极 -> 输出低电平亮）
 * 做法：先把要点亮的位通过 BRR 拉低，再把其余位通过 BSRR 拉高熄灭。
 */
#define SET_COLOR(on_mask) do {                              \
    GPIOB->BRR  = ((on_mask) & LED_MASK);                    \
    GPIOB->BSRR = ((~(on_mask)) & LED_MASK);                 \
} while (0)

/* 七种颜色：三原色 + 三原色两两组合 + 全亮 */
#define COLOR_RED()     SET_COLOR(LED_R_PIN)                          /* 红 */
#define COLOR_GREEN()   SET_COLOR(LED_G_PIN)                          /* 绿 */
#define COLOR_BLUE()    SET_COLOR(LED_B_PIN)                          /* 蓝 */
#define COLOR_YELLOW()  SET_COLOR(LED_R_PIN | LED_G_PIN)              /* 黄 = 红+绿 */
#define COLOR_CYAN()    SET_COLOR(LED_G_PIN | LED_B_PIN)              /* 青 = 绿+蓝 */
#define COLOR_PURPLE()  SET_COLOR(LED_R_PIN | LED_B_PIN)              /* 紫 = 红+蓝 */
#define COLOR_WHITE()   SET_COLOR(LED_R_PIN | LED_G_PIN | LED_B_PIN)  /* 白 = 红+绿+蓝 */
#define COLOR_OFF()     SET_COLOR(0u)                                 /* 全灭 */

#define STEP_MS  500u    /* 每种颜色保持 500ms */

int main(void)
{
    /* 【第一步】开启 GPIOB 时钟
     * RCC->APB2ENR bit3 = IOPBEN，写 1 使能 GPIOB
     */
    RCC->APB2ENR |= (1u << 3);

    /* 【第二步】配置 PB0 / PB1 / PB5 为推挽输出 50MHz
     * GPIOB->CRL 每引脚 4 位：
     *   PB0 -> [3:0], PB1 -> [7:4], PB5 -> [23:20]
     * 每 4 位写 0x3：MODE=11(输出50MHz), CNF=00(推挽输出)
     * 先清零这些位再写入，避免影响其他引脚。
     */
    GPIOB->CRL &= ~((0xFu << 0) | (0xFu << 4) | (0xFu << 20));   /* 清 PB0/PB1/PB5 */
    GPIOB->CRL |=  ((0x3u << 0) | (0x3u << 4) | (0x3u << 20));   /* 推挽输出 50MHz */

    /* 【第三步】初始全灭：共阳极接 3V3，输出高电平熄灭 */
    COLOR_OFF();

    /* 【第四步】七色循环 */
    while (1)
    {
        COLOR_RED();    DELAY(STEP_MS);   /* 红 */
        COLOR_GREEN();  DELAY(STEP_MS);   /* 绿 */
        COLOR_BLUE();   DELAY(STEP_MS);   /* 蓝 */
        COLOR_YELLOW(); DELAY(STEP_MS);   /* 黄 */
        COLOR_CYAN();   DELAY(STEP_MS);   /* 青 */
        COLOR_PURPLE(); DELAY(STEP_MS);   /* 紫 */
        COLOR_WHITE();  DELAY(STEP_MS);   /* 白 */
    }
}
