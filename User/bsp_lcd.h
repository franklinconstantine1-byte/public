#ifndef BSP_LCD_H
#define BSP_LCD_H

/* =========================================================================
 * bsp_lcd.h  3.2 寸 TFT 液晶底层驱动接口（野火指南者 JP8 接口）
 *
 * 硬件（原理图已核对）：
 *   接口    JP8 / WF3.2LCD，16 位并口，FSMC Bank1 NORSRAM1
 *   命令    0x60000000（NE1，A16 = 0）
 *   数据    0x60020000（NE1，A16 = 1）
 *   FSMC    D0~D3   = PD14 PD15 PD0  PD1
 *           D4~D12  = PE7 ~ PE15
 *           D13~D15 = PD8  PD9  PD10
 *           A16     = PD11      NE1 = PD7
 *           NOE     = PD4       NWE = PD5
 *   复位    PE1（推挽输出，低有效）
 *   背光    PD12（低电平点亮，高电平熄灭）
 *   触摸    XPT2046 由 bsp_touch.c 独立驱动，LCD 任务负责读取
 *
 * 规格：横屏 320x240，RGB565。
 * 面板：初始化时读 ID 自动适配 ILI9341(0x9341) / ST7789V(0x8552)，
 *       读不到时按 BSP_LCD_DEFAULT_PANEL 回退。
 *
 * 【使用约束】
 *   1. BSP_LCD_Init() 内部用 vTaskDelay 做复位与屏上电延时，
 *      必须在 FreeRTOS 任务里调用（调度器已启动），不能在 main() 里
 *      调度器启动前调用。
 *   2. Init 全程保持背光关闭。推荐流程：
 *          BSP_LCD_Init();
 *          BSP_LCD_Blit(0, 0, 320, 240, fb);   -- 先刷满首帧
 *          BSP_LCD_Backlight(1);               -- 再点亮，避免闪白屏
 *   3. 本驱动不关中断、不改 SysTick、不使用 PE6（PE6 是 DHT11 数据线）。
 *   4. 三个函数均不是线程安全的：多任务调用 Blit 时请自行加互斥。
 * ========================================================================= */

#include <stdint.h>

/* ---------------- 屏幕几何 ---------------- */
#define BSP_LCD_WIDTH          320u
#define BSP_LCD_HEIGHT         240u

/* MADCTL (0x36) 横屏，USB 接口朝上。MV=1 时逻辑 X 对应面板行。
 * 相对 0xE8 仅清除 MY，修正左右镜像，保留上下方向、BGR 和 320x240 窗口。 */
#define BSP_LCD_MADCTL_ILI9341 0x68u
#define BSP_LCD_MADCTL_ST7789V 0x68u

/* ---------------- 读不到 ID 时的回退面板 ----------------
 * 0 = ILI9341（野火指南者标配屏），1 = ST7789V */
#define BSP_LCD_DEFAULT_PANEL  0u

/* ---------------- 对外接口 ---------------- */

/* 初始化 FSMC、GPIO、复位、读 ID 并下发面板初始化序列。
 * 返回时屏幕已处于"可写 GRAM"状态，但背光仍关闭。 */
void BSP_LCD_Init(void);

/* 背光开关。on = 1 点亮（PD12 拉低），on = 0 熄灭（PD12 拉高）。 */
void BSP_LCD_Backlight(uint8_t on);

/* 矩形像素流：把 pixels 指向的 w*h 个 RGB565 像素写入 (x,y) 起的窗口。
 * pixels 按行存放，行间步进 = w。越界部分自动裁剪，pixels 为空或
 * 宽高为 0 时直接返回。 */
void BSP_LCD_Blit(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                  const uint16_t *pixels);

#endif /* BSP_LCD_H */
