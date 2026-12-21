/* 野火指南者 JP8，XPT2046。只在 LCD 任务中读触摸，不占用 EXTI 或定时器。 */
#include "bsp_touch.h"
#include "bsp_lcd.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"

#define TP_CS    GPIO_Pin_13   /* PD13  JP8-24 */
#define TP_CLK   GPIO_Pin_0    /* PE0   JP8-23 */
#define TP_DIN   GPIO_Pin_2    /* PE2   JP8-25 */
#define TP_DOUT  GPIO_Pin_3    /* PE3   JP8-26 */
#define TP_IRQ   GPIO_Pin_4    /* PE4   JP8-27, active low */

/* 12 位差分转换，PD1:PD0=00，转换结束后自动恢复 PENIRQ。 */
#define TP_X     0x90u
#define TP_Y     0xD0u

/* HCLK 72 MHz。软件 SPI 留出建立/保持时间；中断可以正常抢占。 */
static void half_cycle(void)
{
    volatile unsigned i;
    for (i = 0u; i < 8u; ++i) { }
}

static uint16_t read_adc(uint8_t command)
{
    unsigned i;
    uint16_t data = 0u;
    GPIO_ResetBits(GPIOD, TP_CS);
    for (i = 0u; i < 8u; ++i)
    {
        if (command & 0x80u) { GPIO_SetBits(GPIOE, TP_DIN); }
        else { GPIO_ResetBits(GPIOE, TP_DIN); }
        command = (uint8_t)(command << 1);
        half_cycle();
        GPIO_SetBits(GPIOE, TP_CLK);
        half_cycle();
        GPIO_ResetBits(GPIOE, TP_CLK);
    }
    /* DIN 的最后一位为 0。读回 1 个空位、12 位数据、3 个尾位。 */
    for (i = 0u; i < 16u; ++i)
    {
        half_cycle();
        GPIO_SetBits(GPIOE, TP_CLK);
        half_cycle();
        data = (uint16_t)((data << 1) | GPIO_ReadInputDataBit(GPIOE, TP_DOUT));
        GPIO_ResetBits(GPIOE, TP_CLK);
    }
    half_cycle();
    GPIO_SetBits(GPIOD, TP_CS);
    return (uint16_t)((data >> 3) & 0x0FFFu);
}

void BSP_Touch_Init(void)
{
    GPIO_InitTypeDef g;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD | RCC_APB2Periph_GPIOE, ENABLE);
    GPIO_SetBits(GPIOD, TP_CS);
    g.GPIO_Pin = TP_CS;
    g.GPIO_Mode = GPIO_Mode_Out_PP;
    g.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(GPIOD, &g);
    GPIO_ResetBits(GPIOE, TP_CLK | TP_DIN);
    g.GPIO_Pin = TP_CLK | TP_DIN;
    GPIO_Init(GPIOE, &g);
    g.GPIO_Mode = GPIO_Mode_IPU;
    g.GPIO_Pin = TP_IRQ | TP_DOUT;
    GPIO_Init(GPIOE, &g);
    (void)read_adc(TP_X);  /* MCU 单独复位时也使能笔中断输出 */
}

uint8_t BSP_Touch_Down(void)
{
    return (uint8_t)(GPIO_ReadInputDataBit(GPIOE, TP_IRQ) == 0u);
}

static int32_t median_adc(uint8_t command)
{
    uint16_t a = read_adc(command);
    uint16_t b = read_adc(command);
    uint16_t c = read_adc(command);
    uint16_t t;
    if (a > b) { t = a; a = b; b = t; }
    if (c < a) { return a; }
    return (c < b) ? c : b;
}

uint8_t BSP_Touch_Read(uint16_t *x, uint16_t *y)
{
    int32_t rx, ry, px, py;
    if (!BSP_Touch_Down()) { return 0u; }
    rx = median_adc(TP_X);
    ry = median_adc(TP_Y);
    if (!BSP_Touch_Down()) { return 0u; }

    /* 野火《指南者》电阻触摸屏示例，扫描方式 3 (MADCTL=0x68)。
     * 出厂屏参考系数放大 10^6，四舍五入。更换面板可在此修正。 */
    px = (89743 * rx - 289 * ry - 20612209 + 500000) / 1000000;
    py = (-1374 * rx + 64451 * ry - 16054003 + 500000) / 1000000;
    if (px < 0 || px >= (int32_t)BSP_LCD_WIDTH ||
        py < 0 || py >= (int32_t)BSP_LCD_HEIGHT) { return 0u; }
    *x = (uint16_t)px;
    *y = (uint16_t)py;
    return 1u;
}
