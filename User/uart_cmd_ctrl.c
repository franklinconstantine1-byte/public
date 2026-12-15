/* =========================================================================
 * uart_cmd_ctrl.c   串口命令控制蜂鸣器与七色灯（独立实验固件）
 *
 * 【工程化分层：单文件内按职责分 5 层，互不串味】
 *   1) 配置段   ：引脚 / 极性 / 时序 / 串口参数全部集中成宏，业务代码不改
 *   2) 硬件层   ：BSP 风格，唯一直接调用标准外设库函数的地方
 *   3) 命令层   ：串口收字节 -> 解析成命令 -> 只改状态位，绝不做耗时动作
 *   4) 任务层   ：非阻塞状态机，按 1ms 时基推进七色闪烁
 *   5) 调度入口 ：main 里 for(;;) 依次轮询各层，无死等、无阻塞延时
 *   蜂鸣器与 LED 各用独立状态变量，命令之间互不干扰、随时可单独调用。
 *
 * 【功能】USART1 PA9/PA10，115200 / 8N1 / 无流控，串口助手发送单个字符：
 *     '1' -> 蜂鸣器响
 *     '2' -> 蜂鸣器停
 *     '3' -> 七色灯闪烁（7 色 x 亮 400ms + 灭 100ms，循环）
 *     '4' -> 七色灯灭
 *     '0' -> 一切操作停止（蜂鸣器停 + 七色灯灭 + 状态机复位），
 *            并由串口输出 '0' 作为停止确认
 *   其它字符一律忽略。上电默认：灯全灭、蜂鸣器静音。
 *
 *   ★ 关于"串口输出 0，一切操作停止"：按"输入 '0' 停一切"实现，
 *     同时在停止后回发一个 '0' 字符作为状态反馈，两种理解都能覆盖。
 *     若不需要这个回显，把 CMD_ACK_ON_STOP 改成 0u 即可。
 *
 * 【硬件】STM32F103，HCLK 72MHz（启动文件 SystemInit() 已配好）
 *   蜂鸣器 PA8 高电平响；RGB 共阳极 PB5(红)/PB0(绿)/PB1(蓝)，低电平点亮
 *
 * 【独立编译】ARMCC V5.05 --c90，与 startup_stm32f10x_hd.s / core_cm3.c /
 *   system_stm32f10x.c / misc.c / stm32f10x_gpio.c / stm32f10x_rcc.c /
 *   stm32f10x_usart.c 一起链接，fromelf 生成 Output\Hex_UartCmdCtrl.hex。
 *   本文件自带 main() 与 SysTick_Handler()，是一个完整可独立烧录的固件；
 *   >>> 不要加进主 Keil 工程 USER 组 <<< 否则与 main.c / bsp.c 重复定义。
 * ========================================================================= */

#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_usart.h"

/* ================= 1) 配置段：换板子 / 换参数只改这里 ================= */

#define CMD_USART           USART1
#define CMD_BAUDRATE        115200u
#define CMD_UART_GPIO       GPIOA
#define CMD_TX_PIN          GPIO_Pin_9        /* PA9  = USART1_TX */
#define CMD_RX_PIN          GPIO_Pin_10       /* PA10 = USART1_RX */
#define CMD_GPIO_RCC        (uint32_t)(RCC_APB2Periph_GPIOA | \
                                      RCC_APB2Periph_GPIOB | \
                                      RCC_APB2Periph_USART1)

#define BEEP_PORT           GPIOA
#define BEEP_PIN            GPIO_Pin_8
#define BEEP_ACTIVE_LEVEL   1u                /* 高电平响 */

#define LED_PORT            GPIOB
#define LED_R_PIN           GPIO_Pin_5        /* PB5 红 */
#define LED_G_PIN           GPIO_Pin_0        /* PB0 绿 */
#define LED_B_PIN           GPIO_Pin_1        /* PB1 蓝 */
#define LED_MASK            (uint16_t)(GPIO_Pin_0 | GPIO_Pin_1 | GPIO_Pin_5)
#define LED_ACTIVE_LEVEL    0u                /* 共阳：低电平点亮 */

#define TICK_HZ             1000u             /* SysTick 1ms 一次 */
#define LED_ON_MS           400u              /* 每色点亮 */
#define LED_OFF_MS          100u              /* 颜色之间熄灭 */
#define LED_STEPS           14u               /* 7 色 x (亮 + 灭) */

#define CMD_CHAR_BEEP_ON    '1'
#define CMD_CHAR_BEEP_OFF   '2'
#define CMD_CHAR_LED_BLINK  '3'
#define CMD_CHAR_LED_OFF    '4'
#define CMD_CHAR_STOP_ALL   '0'
#define CMD_ACK_ON_STOP     1u                /* 停止后是否由串口回发 '0' */

/* ================= 2) 硬件层：唯一直接用库函数的地方 ================= */

static volatile uint32_t g_ms = 0u;

/* SysTick 1ms 时基：所有状态机共用这一个时间源 */
void SysTick_Handler(void)
{
    g_ms++;
}

static uint32_t HW_GetTick(void)
{
    return g_ms;
}

/* 无符号减半空间判超时，tick 回绕也安全 */
static unsigned char HW_TimeReached(uint32_t t)
{
    return ((uint32_t)(g_ms - t) < 0x80000000u) ? 1u : 0u;
}

static void HW_BeepSet(unsigned char on)
{
#if (BEEP_ACTIVE_LEVEL == 1u)
    if (on != 0u) { GPIO_SetBits(BEEP_PORT, BEEP_PIN); }
    else          { GPIO_ResetBits(BEEP_PORT, BEEP_PIN); }
#else
    if (on != 0u) { GPIO_ResetBits(BEEP_PORT, BEEP_PIN); }
    else          { GPIO_SetBits(BEEP_PORT, BEEP_PIN); }
#endif
}

static void HW_LED_SetColor(uint16_t onMask)
{
    /* 点亮位拉低、其余位拉高（共阳）；改 LED_ACTIVE_LEVEL 极性自动反转 */
#if (LED_ACTIVE_LEVEL == 0u)
    GPIO_ResetBits(LED_PORT, (uint16_t)(onMask & LED_MASK));
    GPIO_SetBits(LED_PORT, (uint16_t)((~onMask) & LED_MASK));
#else
    GPIO_SetBits(LED_PORT, (uint16_t)(onMask & LED_MASK));
    GPIO_ResetBits(LED_PORT, (uint16_t)((~onMask) & LED_MASK));
#endif
}

static void HW_LED_AllOff(void)
{
    HW_LED_SetColor(0u);
}

/* 串口：轮询收一个字节，非阻塞；返回 0 表示没收到 */
static unsigned char HW_UartTryGetChar(char *ch)
{
    if (USART_GetFlagStatus(CMD_USART, USART_FLAG_RXNE) == RESET)
    {
        return 0u;
    }
    /* 先截成 unsigned char 取低 8 位，再存进 char，字节按位不变 */
    *ch = (char)(unsigned char)USART_ReceiveData(CMD_USART);
    return 1u;
}

/* 串口：等 TXE 后发一个字节（只在停止确认时用一次，不会长时间占用 CPU） */
static void HW_UartPutChar(char ch)
{
    while (USART_GetFlagStatus(CMD_USART, USART_FLAG_TXE) == RESET)
    {
        /* 轮询等待 */
    }
    /* 先还原成 unsigned char 再扩成 16 位，高字节必为 0 */
    USART_SendData(CMD_USART, (uint16_t)(unsigned char)ch);
}

static void HW_Init(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef uart;

    RCC_APB2PeriphClockCmd(CMD_GPIO_RCC, ENABLE);

    /* PA9 复用推挽输出 / PA10 浮空输入 */
    gpio.GPIO_Pin   = CMD_TX_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(CMD_UART_GPIO, &gpio);

    gpio.GPIO_Pin  = CMD_RX_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(CMD_UART_GPIO, &gpio);

    /* PA8 蜂鸣器推挽输出 */
    gpio.GPIO_Pin   = BEEP_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(BEEP_PORT, &gpio);

    /* PB0 / PB1 / PB5 七色灯推挽输出 */
    gpio.GPIO_Pin   = LED_MASK;
    gpio.GPIO_Mode  = GPIO_Mode_Out_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(LED_PORT, &gpio);

    uart.USART_BaudRate            = CMD_BAUDRATE;
    uart.USART_WordLength          = USART_WordLength_8b;
    uart.USART_StopBits            = USART_StopBits_1;
    uart.USART_Parity              = USART_Parity_No;
    uart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    uart.USART_Mode                = (uint16_t)(USART_Mode_Rx | USART_Mode_Tx);
    USART_Init(CMD_USART, &uart);
    USART_Cmd(CMD_USART, ENABLE);

    /* 上电安全状态 */
    HW_LED_AllOff();
    HW_BeepSet(0u);

    SysTick_Config(SystemCoreClock / TICK_HZ);
}

/* ================= 3) 状态与任务层 ================= */

typedef struct
{
    unsigned char beep;      /* 蜂鸣器状态：与 LED 完全独立 */
    unsigned char led_run;   /* 七色闪烁是否运行 */
    unsigned char step;      /* 0..13：偶数显示颜色，奇数熄灭 */
    uint32_t      next;      /* 下一步的 tick 时刻 */
} AppCtx_t;

static AppCtx_t s_app;

/* 颜色表放在模块内部自治：7 色，外部只通过 Start / Stop 控制 */
static const uint16_t COLOR_TABLE[7] =
{
    LED_R_PIN,                                    /* 红 */
    LED_G_PIN,                                    /* 绿 */
    LED_B_PIN,                                    /* 蓝 */
    LED_R_PIN | LED_G_PIN,                        /* 黄 = 红 + 绿 */
    LED_G_PIN | LED_B_PIN,                        /* 青 = 绿 + 蓝 */
    LED_R_PIN | LED_B_PIN,                        /* 紫 = 红 + 蓝 */
    LED_R_PIN | LED_G_PIN | LED_B_PIN             /* 白 = 红 + 绿 + 蓝 */
};

static void APP_LedTask(void)
{
    uint32_t now;

    if (s_app.led_run == 0u || HW_TimeReached(s_app.next) == 0u)
    {
        return;                    /* 停跑或时间未到，立刻让出 CPU */
    }

    now = HW_GetTick();
    if ((s_app.step & 1u) == 0u)
    {
        HW_LED_SetColor(COLOR_TABLE[s_app.step >> 1]);
        s_app.next = now + LED_ON_MS;
    }
    else
    {
        HW_LED_AllOff();
        s_app.next = now + LED_OFF_MS;
    }

    s_app.step++;
    if (s_app.step >= LED_STEPS)
    {
        s_app.step = 0u;
    }
}

static void APP_LedStart(void)
{
    s_app.led_run = 1u;
    s_app.step    = 0u;
    s_app.next    = HW_GetTick();   /* 立即显示第一种颜色 */
}

static void APP_LedStop(void)
{
    s_app.led_run = 0u;
    s_app.step    = 0u;
    HW_LED_AllOff();                /* 退出时归还硬件，不残留状态 */
}

static void APP_BeepSet(unsigned char on)
{
    s_app.beep = on;
    HW_BeepSet(on);
}

static void APP_StopAll(void)
{
    APP_BeepSet(0u);
    APP_LedStop();
#if (CMD_ACK_ON_STOP == 1u)
    HW_UartPutChar(CMD_CHAR_STOP_ALL);   /* 串口输出 '0' 作为停止确认 */
#endif
}

/* 命令层：只做"收字符 -> 改状态"，不做任何耗时动作 */
static void APP_CommandTask(void)
{
    char ch;

    if (HW_UartTryGetChar(&ch) == 0u)
    {
        return;
    }

    switch (ch)
    {
    case CMD_CHAR_BEEP_ON:
        APP_BeepSet(1u);
        break;
    case CMD_CHAR_BEEP_OFF:
        APP_BeepSet(0u);
        break;
    case CMD_CHAR_LED_BLINK:
        APP_LedStart();
        break;
    case CMD_CHAR_LED_OFF:
        APP_LedStop();
        break;
    case CMD_CHAR_STOP_ALL:
        APP_StopAll();
        break;
    default:
        break;                     /* 其它字符忽略 */
    }
}

/* ================= 4) 调度入口 ================= */

int main(void)
{
    s_app.beep    = 0u;
    s_app.led_run = 0u;
    s_app.step    = 0u;
    s_app.next    = 0u;

    HW_Init();

    for (;;)
    {
        APP_CommandTask();
        APP_LedTask();
    }
}
