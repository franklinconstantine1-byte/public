/**
 * =========================================================================
 * bsp_lcd.c  3.2 寸 TFT 液晶底层驱动实现（野火指南者 JP8 / FSMC 16 位）
 *
 * 依赖：STM32F10x 标准外设库 V3.5、FreeRTOS（仅用 vTaskDelay）。
 * 约束：ARMCC5 C90 语法；不关中断、不重设 SysTick、不触碰 PE6。
 * =========================================================================
 */

#include "bsp_lcd.h"

#include "stm32f10x.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_fsmc.h"

#include "FreeRTOS.h"
#include "task.h"

/* =========================================================================
 * FSMC 地址与寄存器
 *   Bank1 NORSRAM1 基址 0x60000000；A16 决定命令/数据：
 *   A16 = 0 -> 0x60000000（命令），A16 = 1 -> 0x60020000（数据）
 * ========================================================================= */
#define LCD_CMD_ADDR        0x60000000u
#define LCD_DATA_ADDR       0x60020000u

#define LCD_CMD_REG         (*((volatile uint16_t *)LCD_CMD_ADDR))
#define LCD_DATA_REG        (*((volatile uint16_t *)LCD_DATA_ADDR))

/* =========================================================================
 * 面板通用命令（ILI9341 与 ST7789V 这部分命令码一致）
 * ========================================================================= */
#define LCD_CMD_SLPOUT      0x11u   /* 退出睡眠 */
#define LCD_CMD_DISPON      0x29u   /* 开显示 */
#define LCD_CMD_MADCTL      0x36u   /* 显存访问方向 */
#define LCD_CMD_COLMOD      0x3Au   /* 像素格式 */
#define LCD_CMD_CASET       0x2Au   /* 列地址范围 */
#define LCD_CMD_PASET       0x2Bu   /* 行地址范围 */
#define LCD_CMD_RAMWR       0x2Cu   /* 写显存 */

/* 读 ID 命令 */
#define LCD_CMD_RDID_ILI    0xD3u   /* ILI9341 专用：读回 0x9341 */
#define LCD_CMD_RDID_ST     0x04u   /* ST7789V：读回 0x8552 */

/* 期望的 ID */
#define LCD_ID_ILI9341      0x9341u
#define LCD_ID_ST7789V      0x8552u

/* 像素格式：RGB565 */
#define LCD_COLMOD_16BIT    0x55u

/* 面板编号 */
#define PANEL_ILI9341       0u
#define PANEL_ST7789V       1u

/* =========================================================================
 * FSMC 时序（HCLK = 72MHz，FSMC 时钟 = HCLK，1 周期约 13.9ns）
 *   写：ADDSET=2 + DATAST=6 -> 约 10 周期 ≈ 139ns，满足 ILI9341(tWC>=100ns)
 *       与 ST7789V(tWC>=66ns) 的写周期要求。
 *   读：ADDSET=2 + DATAST=32 -> 约 36 周期 ≈ 500ns，仅初始化读 ID 用，
 *       留足余量保证读时序稳定。
 * ========================================================================= */
#define FSMC_WR_ADDSET      2u
#define FSMC_WR_DATAST      6u
#define FSMC_RD_ADDSET      2u
#define FSMC_RD_DATAST      32u

/* =========================================================================
 * 引脚掩码
 *   GPIOD：FSMC D0/D1/D2/D3、D13/D14/D15、NOE、NWE、NE1、A16 + 背光 PD12
 *   GPIOE：FSMC D4~D12（PE7~PE15） + 复位 PE1
 *   注意：PE6 是 DHT11 数据线，全程不配置、不读写。
 * ========================================================================= */
#define LCD_FSMC_PD_PINS    (GPIO_Pin_0  | GPIO_Pin_1  | GPIO_Pin_4  | \
                             GPIO_Pin_5  | GPIO_Pin_7  | GPIO_Pin_8  | \
                             GPIO_Pin_9  | GPIO_Pin_10 | GPIO_Pin_11 | \
                             GPIO_Pin_14 | GPIO_Pin_15)

#define LCD_FSMC_PE_PINS    (GPIO_Pin_7  | GPIO_Pin_8  | GPIO_Pin_9  | \
                             GPIO_Pin_10 | GPIO_Pin_11 | GPIO_Pin_12 | \
                             GPIO_Pin_13 | GPIO_Pin_14 | GPIO_Pin_15)

#define LCD_BL_PIN          GPIO_Pin_12    /* PD12，低电平点亮 */
#define LCD_BL_PORT         GPIOD
#define LCD_RST_PIN         GPIO_Pin_1     /* PE1，低电平复位 */
#define LCD_RST_PORT        GPIOE

/* =========================================================================
 * 初始化命令序列：每条 = 命令码 + 参数个数 + 参数（最长 16 字节）
 * ========================================================================= */
typedef struct
{
    uint8_t cmd;
    uint8_t len;
    uint8_t data[16];
} lcd_cmd_t;

/* ILI9341 电源 / 时序 / 伽马配置（不含 SLPOUT 与 DISPON） */
static const lcd_cmd_t g_seq_ili9341[] =
{
    { 0xCFu, 3u,  { 0x00u, 0xC1u, 0x30u } },
    { 0xEDu, 4u,  { 0x64u, 0x03u, 0x12u, 0x81u } },
    { 0xE8u, 3u,  { 0x85u, 0x00u, 0x78u } },
    { 0xCBu, 5u,  { 0x39u, 0x2Cu, 0x00u, 0x34u, 0x02u } },
    { 0xF7u, 1u,  { 0x20u } },
    { 0xEAu, 2u,  { 0x00u, 0x00u } },
    { 0xB1u, 2u,  { 0x00u, 0x18u } },
    { 0xB6u, 3u,  { 0x08u, 0x82u, 0x27u } },
    { 0xC0u, 1u,  { 0x1Cu } },
    { 0xC1u, 1u,  { 0x01u } },
    { 0xC5u, 2u,  { 0x45u, 0x15u } },
    { 0xC7u, 1u,  { 0xA7u } },
    { 0xF2u, 1u,  { 0x00u } },
    { 0x26u, 1u,  { 0x01u } },
    { 0xE0u, 15u, { 0x0Fu, 0x31u, 0x2Bu, 0x0Cu, 0x0Eu, 0x08u, 0x4Eu,
                    0xF1u, 0x37u, 0x07u, 0x10u, 0x03u, 0x0Eu, 0x09u, 0x00u } },
    { 0xE1u, 15u, { 0x00u, 0x0Eu, 0x14u, 0x03u, 0x11u, 0x07u, 0x31u,
                    0xC1u, 0x48u, 0x08u, 0x0Fu, 0x0Cu, 0x31u, 0x36u, 0x0Fu } }
};

/* ST7789V 门控 / VCOM / 伽马配置（不含 SLPOUT 与 DISPON） */
static const lcd_cmd_t g_seq_st7789v[] =
{
    { 0xB2u, 5u,  { 0x0Cu, 0x0Cu, 0x00u, 0x33u, 0x33u } },
    { 0xB7u, 1u,  { 0x35u } },
    { 0xBBu, 1u,  { 0x28u } },
    { 0xC0u, 1u,  { 0x2Cu } },
    { 0xC2u, 1u,  { 0x01u } },
    { 0xC3u, 1u,  { 0x10u } },
    { 0xC4u, 1u,  { 0x20u } },
    { 0xC6u, 1u,  { 0x0Fu } },
    { 0xD0u, 2u,  { 0xA4u, 0xA1u } },
    { 0xE0u, 14u, { 0xD0u, 0x00u, 0x02u, 0x07u, 0x0Au, 0x32u, 0x48u, 0x54u,
                    0x49u, 0x27u, 0x01u, 0x0Du, 0x06u, 0x32u } },
    { 0xE1u, 14u, { 0xD0u, 0x00u, 0x02u, 0x07u, 0x0Au, 0x32u, 0x4Bu, 0x4Cu,
                    0x38u, 0x2Au, 0x0Eu, 0x0Du, 0x0Bu, 0x36u } }
};

/* =========================================================================
 * 内部函数
 * ========================================================================= */

/* 毫秒延时：复用 FreeRTOS 节拍（configTICK_RATE_HZ = 1000）。
 * 不占用定时器、不改 SysTick，调用方任务在此阻塞让出 CPU。 */
static void lcd_delay_ms(uint16_t ms)
{
    vTaskDelay(pdMS_TO_TICKS(ms) + 1u);
}

/* 下发一条命令 + 参数序列 */
static void lcd_send_seq(const lcd_cmd_t *seq, uint16_t count)
{
    uint16_t i;
    uint8_t  j;

    for (i = 0u; i < count; i++)
    {
        LCD_CMD_REG = seq[i].cmd;
        for (j = 0u; j < seq[i].len; j++)
        {
            LCD_DATA_REG = seq[i].data[j];
        }
    }
}

/* 读一个 16 位数据（FSMC 16 位总线，高字节为 0） */
static uint16_t lcd_read_data(void)
{
    return (uint16_t)(LCD_DATA_REG & 0xffu);
}

/* 读面板 ID：先按 ILI9341 的 0xD3 读，不匹配再按 ST7789 的 0x04 读。
 * 两个命令都是"1 个哑元 + 3 个数据字节"，取最后两字节拼成 16 位 ID。 */
static uint16_t lcd_read_id(void)
{
    uint16_t id;
    uint16_t id2;
    uint16_t id3;

    LCD_CMD_REG = LCD_CMD_RDID_ILI;
    (void)lcd_read_data();             /* dummy */
    (void)lcd_read_data();             /* ID1，ILI9341 恒为 0x00 */
    id2 = lcd_read_data();             /* 期望 0x93 */
    id3 = lcd_read_data();             /* 期望 0x41 */
    id  = (uint16_t)((id2 << 8) | id3);
    if (id == LCD_ID_ILI9341)
    {
        return id;
    }

    LCD_CMD_REG = LCD_CMD_RDID_ST;
    (void)lcd_read_data();             /* dummy */
    (void)lcd_read_data();             /* ID1 = 0x85 */
    id2 = lcd_read_data();             /* 期望 0x85 */
    id3 = lcd_read_data();             /* 期望 0x52 */
    id  = (uint16_t)((id2 << 8) | id3);

    return id;
}

/* 设置显存写入窗口（含首尾，闭区间） */
static void lcd_set_window(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    LCD_CMD_REG  = LCD_CMD_CASET;
    LCD_DATA_REG = (uint16_t)(x0 >> 8);
    LCD_DATA_REG = (uint16_t)(x0 & 0xFFu);
    LCD_DATA_REG = (uint16_t)(x1 >> 8);
    LCD_DATA_REG = (uint16_t)(x1 & 0xFFu);

    LCD_CMD_REG  = LCD_CMD_PASET;
    LCD_DATA_REG = (uint16_t)(y0 >> 8);
    LCD_DATA_REG = (uint16_t)(y0 & 0xFFu);
    LCD_DATA_REG = (uint16_t)(y1 >> 8);
    LCD_DATA_REG = (uint16_t)(y1 & 0xFFu);
}

/* =========================================================================
 * 对外接口
 * ========================================================================= */

void BSP_LCD_Init(void)
{
    GPIO_InitTypeDef            gpio;
    FSMC_NORSRAMTimingInitTypeDef rd_timing;
    FSMC_NORSRAMTimingInitTypeDef wr_timing;
    FSMC_NORSRAMInitTypeDef     fsmc;
    uint16_t                    id;
    uint8_t                     panel;

    /* ---- 1. 开时钟：GPIOD / GPIOE 在 APB2，FSMC 在 AHB ---- */
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOD | RCC_APB2Periph_GPIOE, ENABLE);
    RCC_AHBPeriphClockCmd(RCC_AHBPeriph_FSMC, ENABLE);

    /* ---- 2. 背光 PD12 与复位 PE1：先建成推挽输出并置安全电平 ----
     * 背光低有效，Init 全程拉高 = 熄灭；复位脚先拉高避免误复位。 */
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    gpio.GPIO_Pin   = LCD_BL_PIN;
    GPIO_SetBits(LCD_BL_PORT, LCD_BL_PIN);       /* 背光熄灭 */
    GPIO_Init(LCD_BL_PORT, &gpio);

    gpio.GPIO_Pin   = LCD_RST_PIN;
    GPIO_SetBits(LCD_RST_PORT, LCD_RST_PIN);
    GPIO_Init(LCD_RST_PORT, &gpio);

    /* ---- 3. FSMC 复用引脚（50MHz 复用推挽）----
     * GPIOD：D0~D3、D13~D15、NOE、NWE、NE1、A16
     * GPIOE：D4~D12（PE7~PE15，不含 PE6） */
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    gpio.GPIO_Pin   = LCD_FSMC_PD_PINS;
    GPIO_Init(GPIOD, &gpio);

    gpio.GPIO_Pin   = LCD_FSMC_PE_PINS;
    GPIO_Init(GPIOE, &gpio);

    /* ---- 4. FSMC Bank1 NORSRAM1：16 位 SRAM 模式，读写时序分开 ---- */
    rd_timing.FSMC_AddressSetupTime      = FSMC_RD_ADDSET;
    rd_timing.FSMC_AddressHoldTime       = 0u;
    rd_timing.FSMC_DataSetupTime         = FSMC_RD_DATAST;
    rd_timing.FSMC_BusTurnAroundDuration = 0u;
    rd_timing.FSMC_CLKDivision           = 0u;
    rd_timing.FSMC_DataLatency           = 0u;
    rd_timing.FSMC_AccessMode            = FSMC_AccessMode_A;

    wr_timing.FSMC_AddressSetupTime      = FSMC_WR_ADDSET;
    wr_timing.FSMC_AddressHoldTime       = 0u;
    wr_timing.FSMC_DataSetupTime         = FSMC_WR_DATAST;
    wr_timing.FSMC_BusTurnAroundDuration = 0u;
    wr_timing.FSMC_CLKDivision           = 0u;
    wr_timing.FSMC_DataLatency           = 0u;
    wr_timing.FSMC_AccessMode            = FSMC_AccessMode_A;

    fsmc.FSMC_Bank               = FSMC_Bank1_NORSRAM1;
    fsmc.FSMC_DataAddressMux     = FSMC_DataAddressMux_Disable;
    fsmc.FSMC_MemoryType         = FSMC_MemoryType_SRAM;
    fsmc.FSMC_MemoryDataWidth    = FSMC_MemoryDataWidth_16b;
    fsmc.FSMC_BurstAccessMode    = FSMC_BurstAccessMode_Disable;
    fsmc.FSMC_AsynchronousWait   = FSMC_AsynchronousWait_Disable;
    fsmc.FSMC_WaitSignalPolarity = FSMC_WaitSignalPolarity_Low;
    fsmc.FSMC_WrapMode           = FSMC_WrapMode_Disable;
    fsmc.FSMC_WaitSignalActive   = FSMC_WaitSignalActive_BeforeWaitState;
    fsmc.FSMC_WriteOperation     = FSMC_WriteOperation_Enable;
    fsmc.FSMC_WaitSignal         = FSMC_WaitSignal_Disable;
    fsmc.FSMC_ExtendedMode       = FSMC_ExtendedMode_Enable;
    fsmc.FSMC_WriteBurst         = FSMC_WriteBurst_Disable;
    fsmc.FSMC_ReadWriteTimingStruct = &rd_timing;
    fsmc.FSMC_WriteTimingStruct     = &wr_timing;

    FSMC_NORSRAMInit(&fsmc);
    FSMC_NORSRAMCmd(FSMC_Bank1_NORSRAM1, ENABLE);

    /* ---- 5. 硬件复位：低 20ms -> 高 120ms，等屏内部上电稳定 ---- */
    GPIO_ResetBits(LCD_RST_PORT, LCD_RST_PIN);
    lcd_delay_ms(20u);
    GPIO_SetBits(LCD_RST_PORT, LCD_RST_PIN);
    lcd_delay_ms(120u);

    /* ---- 6. 读 ID 选面板；读不到时按 BSP_LCD_DEFAULT_PANEL 回退 ---- */
    id = lcd_read_id();
    if (id == LCD_ID_ST7789V)
    {
        panel = PANEL_ST7789V;
    }
    else if (id == LCD_ID_ILI9341)
    {
        panel = PANEL_ILI9341;
    }
    else
    {
        panel = (uint8_t)BSP_LCD_DEFAULT_PANEL;
    }

    /* ---- 7. ST7789V 先唤醒；ILI9341 先配置电源时序再唤醒 ---- */
    if (panel == PANEL_ST7789V)
    {
        LCD_CMD_REG = LCD_CMD_SLPOUT;
        lcd_delay_ms(120u);
    }

    /* ---- 8. 方向 + 像素格式 ---- */
    LCD_CMD_REG  = LCD_CMD_MADCTL;
    LCD_DATA_REG = (panel == PANEL_ST7789V) ? BSP_LCD_MADCTL_ST7789V
                                            : BSP_LCD_MADCTL_ILI9341;

    LCD_CMD_REG  = LCD_CMD_COLMOD;
    LCD_DATA_REG = LCD_COLMOD_16BIT;

    /* ---- 9. 面板专用序列 ---- */
    if (panel == PANEL_ST7789V)
    {
        lcd_send_seq(g_seq_st7789v,
                     (uint16_t)(sizeof(g_seq_st7789v) / sizeof(g_seq_st7789v[0])));
    }
    else
    {
        lcd_send_seq(g_seq_ili9341,
                     (uint16_t)(sizeof(g_seq_ili9341) / sizeof(g_seq_ili9341[0])));
        LCD_CMD_REG = LCD_CMD_SLPOUT;
        lcd_delay_ms(120u);
    }

    /* ---- 10. 开显示（背光仍关闭，等上层画完首帧再点亮）---- */
    LCD_CMD_REG = LCD_CMD_DISPON;
    lcd_delay_ms(20u);
}

void BSP_LCD_Backlight(uint8_t on)
{
    /* PD12 低电平点亮 */
    if (on != 0u)
    {
        GPIO_ResetBits(LCD_BL_PORT, LCD_BL_PIN);
    }
    else
    {
        GPIO_SetBits(LCD_BL_PORT, LCD_BL_PIN);
    }
}

void BSP_LCD_Blit(uint16_t x, uint16_t y, uint16_t w, uint16_t h,
                  const uint16_t *pixels)
{
    uint16_t        src_w;
    uint16_t        row;
    uint16_t        col;
    const uint16_t *p;

    if (pixels == 0)
    {
        return;
    }
    if ((w == 0u) || (h == 0u))
    {
        return;
    }
    if ((x >= BSP_LCD_WIDTH) || (y >= BSP_LCD_HEIGHT))
    {
        return;
    }

    /* 越界裁剪：只缩小绘制范围，源数据行步进仍按原始宽度 */
    src_w = w;
    if (((uint32_t)x + (uint32_t)w) > BSP_LCD_WIDTH)
    {
        w = (uint16_t)(BSP_LCD_WIDTH - x);
    }
    if (((uint32_t)y + (uint32_t)h) > BSP_LCD_HEIGHT)
    {
        h = (uint16_t)(BSP_LCD_HEIGHT - y);
    }

    lcd_set_window(x, y, (uint16_t)(x + w - 1u), (uint16_t)(y + h - 1u));
    LCD_CMD_REG = LCD_CMD_RAMWR;

    p = pixels;
    for (row = 0u; row < h; row++)
    {
        for (col = 0u; col < w; col++)
        {
            LCD_DATA_REG = p[col];
        }
        p += src_w;
    }
}
