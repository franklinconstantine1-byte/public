#include "bsp_dht11.h"
#include "app_config.h"

#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"

/* =========================================================================
 * bsp_dht11.c  DHT11 单总线硬件层实现
 *
 * 职责边界（与 bsp.c / bsp_uart.c 分层一致）：
 *   - 本文件只做"引脚初始化 + 单总线时序"：起始信号、应答握手、
 *     逐位读取 40bit 数据、校验和判断。
 *   - 温湿度解析、2s 采样节流、串口打印等业务逻辑在 mod_dht11.c。
 *
 * 时序说明（对照 DHT11 说明书 5.3 节 / 表 7）：
 *   - 起始：主机拉低 >=18ms，再释放总线（上拉恢复高）；
 *   - 应答：传感器拉低 80µs 再拉高 80µs；
 *   - 数据位：低电平 50µs + 高电平 26~28µs 表示"0"，高电平 70µs 表示"1"；
 *   - 高位先出，共 5 字节，最后 1 字节 = 前 4 字节之和。
 *
 * 读位方法（关键，避免"计时高电平"的精度累积误差）：
 *   每位的低电平固定约 50µs，高电平是区分点。正确做法是——
 *     1) 等低电平结束（跳变到高）；
 *     2) 再延时到一个固定采样点（约 40µs，落在 26µs 与 70µs 之间）；
 *     3) 在采样点读电平：仍为高 => "1"，已回到低 => "0"。
 *   这样只做"一次固定延时 + 一次电平判断"，不累加微秒误差，判读可靠。
 *
 * 延时：72MHz 下软件空转延时（约 3~4 条指令/µs，误差 <1µs），
 *   满足单总线 ±数 µs 的容限，无需占用定时器。
 * ========================================================================= */

/* GPIO 输入/输出方向切换（开漏式单总线靠"输入上拉"恢复高电平） */
static void DHT11_PinAsOutput(void)
{
    GPIO_InitTypeDef gpio;

    gpio.GPIO_Pin   = DHT11_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_Out_OD;      /* 开漏输出：拉低或释放 */
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_PORT, &gpio);
}

static void DHT11_PinAsInput(void)
{
    GPIO_InitTypeDef gpio;

    gpio.GPIO_Pin  = DHT11_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IPU;          /* 上拉输入：释放后回到高电平 */
    GPIO_Init(DHT11_PORT, &gpio);
}

static void DHT11_PinLow(void)
{
    GPIO_ResetBits(DHT11_PORT, DHT11_PIN);
}

static void DHT11_PinRelease(void)
{
    GPIO_SetBits(DHT11_PORT, DHT11_PIN);     /* 开漏下置位 = 释放总线 */
}

static uint8_t DHT11_PinRead(void)
{
    return (uint8_t)GPIO_ReadInputDataBit(DHT11_PORT, DHT11_PIN);
}

/* 微秒级精确延时：用 DWT 周期计数器（CYCCNT）实现。
 *
 * 为什么不用 SysTick->VAL：SysTick 是 24 位向下计数器，每 1ms 重装归零，
 * 一旦延时窗口跨越重装边界，VAL 会从 0 突然跳回 72000，"start - cur" 的
 * 无符号回绕会把这个跨越误判成"已走满"，导致延时被大幅缩短——短延时
 * （读位采样 30~40µs、轮询 1µs）在 start 接近 0 时极易中招，进而把 0/1
 * 读错、校验失败。
 *
 * DWT CYCCNT 是 32 位向上计数器，单调递增（72MHz 下约 59s 才回绕一次），
 * 天然无"重装跳变"问题，差值减法恒正确，适合做 µs 级精确计时。
 *
 * 注：STM32F10x 标准库 V3.5 自带的 core_cm3.h 未定义 DWT 结构体与 CYCCNT，
 * 这里用 Cortex-M3 内核固定的寄存器地址直接访问（与 M3 内核手册一致）。 */
#define DWT_CYCCNT   (*(volatile uint32_t *)0xE0001004u)   /* DWT 周期计数寄存器 */
#define DWT_CTRL     (*(volatile uint32_t *)0xE0001000u)   /* DWT 控制寄存器 */
#define DEMCR        (*(volatile uint32_t *)0xE000EDFCu)   /* CoreDebug 调试异常与监控控制 */

static void DHT11_DelayUs(uint32_t us)
{
    uint32_t ticksPerUs = SystemCoreClock / 1000000u;  /* 72MHz -> 72 ticks/µs */
    uint32_t start;
    uint32_t cur;
    uint32_t elapsed;

    while (us > 0u)
    {
        start = DWT_CYCCNT;                            /* 读当前周期计数（向上计数） */
        do
        {
            cur = DWT_CYCCNT;
            elapsed = cur - start;                     /* 单调递增，无回绕隐患 */
        } while (elapsed < ticksPerUs);
        us--;
    }
}

/* 使能 DWT 周期计数器。在 BSP_DHT11_Init 里调用一次即可。 */
static void DHT11_EnableCycleCounter(void)
{
    DEMCR      |= 0x01000000u;    /* TRCENA（位24）：使能跟踪与调试单元 */
    DWT_CYCCNT  = 0u;
    DWT_CTRL   |= 0x00000001u;    /* CYCCNTENA（位0）：使能周期计数器 */
}

void BSP_DHT11_Init(void)
{
    RCC_APB2PeriphClockCmd(DHT11_GPIO_RCC, ENABLE);

    /* 使能 DWT 周期计数器，供 DHT11_DelayUs 做精确 µs 计时 */
    DHT11_EnableCycleCounter();

    /* 上电即把总线释放为高，等待传感器完成初始化（>=1s，由业务层 2s 节流覆盖） */
    DHT11_PinAsOutput();
    DHT11_PinRelease();
}

/* 等待数据线上出现期望电平，超时返回 0，出现返回 1。 */
static unsigned char DHT11_WaitLevel(uint8_t level, uint32_t timeoutUs)
{
    uint32_t waited = 0u;

    while (DHT11_PinRead() != level)
    {
        DHT11_DelayUs(1u);
        waited++;
        if (waited > timeoutUs)
        {
            return 0u;
        }
    }
    return 1u;
}

DHT11_Result_t BSP_DHT11_Read(DHT11_Raw_t *raw)
{
    uint8_t  bit;
    uint8_t  byteIdx;
    uint8_t  sum;

    if (raw == 0)
    {
        return DHT11_ERR_NO_ACK;
    }

    /* 1. 主机起始信号：拉低 >=18ms，再释放，等传感器拉低应答 */
    DHT11_PinAsOutput();
    DHT11_PinLow();
    DHT11_DelayUs(DHT11_START_LOW_US);
    DHT11_PinRelease();

    /* 2. 释放后转输入，等传感器拉低（响应低电平 80µs） */
    DHT11_PinAsInput();
    DHT11_DelayUs(DHT11_HOLD_US);
    if (DHT11_WaitLevel(0u, DHT11_ACK_WAIT_US) == 0u)
    {
        return DHT11_ERR_NO_ACK;
    }

    /* 3. 等响应低电平结束，再等响应高电平结束，进入数据阶段 */
    if (DHT11_WaitLevel(1u, DHT11_ACK_WAIT_US) == 0u)
    {
        return DHT11_ERR_NO_ACK;
    }
    if (DHT11_WaitLevel(0u, DHT11_BIT_WAIT_US) == 0u)
    {
        return DHT11_ERR_NO_ACK;
    }

    /* 4. 读 40bit：每位 = 50µs 低电平 + 高电平(26µs=0 / 70µs=1)，位间无间隔。
     *    正确读法（关键，消除上一版"读位后未等高电平结束"导致的错位）：
     *      a) 等本位的低电平结束（跳变到高）；
     *      b) 延时到一个采样点（约 35µs，落在 26µs 与 70µs 之间）；
     *      c) 采样点读电平：仍高 => "1"，已回低 => "0"；
     *      d) 等本位的这个高电平结束（回到低），确保下一位从低电平开始。
     *    第 d) 步绝不能省：DHT11 位间无间隔，上一位的高电平若未等到结束，
     *    下一位的"等低电平结束"会立即误判为"已跳高"，导致后续全错位。 */
    for (byteIdx = 0u; byteIdx < 5u; byteIdx++)
    {
        raw->data[byteIdx] = 0u;

        for (bit = 0u; bit < 8u; bit++)
        {
            /* a) 等本位的低电平（约 50µs）结束，跳到高电平 */
            if (DHT11_WaitLevel(1u, DHT11_BIT_WAIT_US) == 0u)
            {
                return DHT11_ERR_NO_ACK;
            }

            /* b) 固定延时到采样点：约 35µs，落在"0"的 26µs 与"1"的 70µs 之间 */
            DHT11_DelayUs(DHT11_SAMPLE_US);

            /* c) 采样点读电平：仍为高 => "1"，已回低 => "0" */
            raw->data[byteIdx] <<= 1;
            if (DHT11_PinRead() != 0u)
            {
                raw->data[byteIdx] |= 0x01u;
            }

            /* d) 等本位的这个高电平结束（回到低），为下一位做准备 */
            if (DHT11_WaitLevel(0u, DHT11_BIT_WAIT_US) == 0u)
            {
                return DHT11_ERR_NO_ACK;
            }
        }
    }

    /* 5. 校验：校验和 = 前 4 字节之和 */
    sum = (uint8_t)(raw->data[0] + raw->data[1] + raw->data[2] + raw->data[3]);
    if (sum != raw->data[4])
    {
        return DHT11_ERR_CHECKSUM;
    }

    return DHT11_OK;
}
