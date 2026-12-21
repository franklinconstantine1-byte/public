/* 野火指南者 + 外接 MPU-6050。PB7 保持普通开漏 GPIO，避开 FSMC_NADV 复用。
 * JP5-1/2 连接 SCL/SDA；与板载 AT24C02 共用 3.3V 上拉，仅访问 MPU 地址。
 * 单主机软件 I2C，不关中断、不重设系统时基。 */
#include "bsp_mpu6050.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "FreeRTOS.h"
#include "task.h"

#define SCL GPIO_Pin_6
#define SDA GPIO_Pin_7
#define RELEASE(pin) GPIO_SetBits(GPIOB, (pin))
#define LOW(pin)     GPIO_ResetBits(GPIOB, (pin))
#define LEVEL(pin)   GPIO_ReadInputDataBit(GPIOB, (pin))

#define REG_DIV     0x19u
#define REG_FILTER  0x1Au
#define REG_ACCEL   0x1Cu
#define REG_IRQ_EN  0x38u
#define REG_STATUS  0x3Au
#define REG_POWER   0x6Bu
#define REG_PWR2    0x6Cu
#define REG_ID      0x75u

static uint8_t address;  /* 7-bit */

/* 72 MHz，留足标准模式 SCL 高、低电平时间；允许任务抢占。 */
static void pause_bus(void)
{
    unsigned i;
    for (i = 0u; i < 90u; ++i) { __NOP(); }
}

static uint8_t raise_clock(void)
{
    unsigned limit = 256u;
    RELEASE(SCL);
    while (!LEVEL(SCL))
    {
        if (--limit == 0u) { return 0u; }
    }
    pause_bus();
    return 1u;
}

static uint8_t stop_bus(void)
{
    uint8_t ok;
    LOW(SCL);
    LOW(SDA);
    pause_bus();
    ok = raise_clock();
    RELEASE(SDA);
    pause_bus();
    return (uint8_t)(ok && LEVEL(SDA));
}

static uint8_t start_bus(void)
{
    RELEASE(SDA);
    pause_bus();
    if (!raise_clock() || !LEVEL(SDA)) { return 0u; }
    LOW(SDA);
    pause_bus();
    LOW(SCL);
    return 1u;
}

static uint8_t write_byte(uint8_t value)
{
    uint8_t mask, ack;
    for (mask = 0x80u; mask; mask >>= 1)
    {
        if (value & mask) { RELEASE(SDA); }
        else { LOW(SDA); }
        pause_bus();
        if (!raise_clock()) { return 0u; }
        LOW(SCL);
    }
    RELEASE(SDA);
    pause_bus();
    if (!raise_clock()) { return 0u; }
    ack = (uint8_t)!LEVEL(SDA);
    LOW(SCL);
    return ack;
}

static uint8_t read_byte(uint8_t *out, uint8_t last)
{
    unsigned i;
    uint8_t value = 0u;
    RELEASE(SDA);
    for (i = 0u; i < 8u; ++i)
    {
        pause_bus();
        if (!raise_clock()) { return 0u; }
        value = (uint8_t)((value << 1) | LEVEL(SDA));
        LOW(SCL);
    }
    if (!last) { LOW(SDA); }   /* 最后一个字节发 NACK */
    pause_bus();
    if (!raise_clock()) { return 0u; }
    LOW(SCL);
    RELEASE(SDA);
    *out = value;
    return 1u;
}

static uint8_t write_reg(uint8_t reg, uint8_t value)
{
    uint8_t ok = (uint8_t)(start_bus() && write_byte((uint8_t)(address << 1)) &&
                           write_byte(reg) && write_byte(value));
    return (uint8_t)(stop_bus() && ok);
}

static uint8_t read_regs(uint8_t reg, uint8_t *p, unsigned n)
{
    uint8_t ok = (uint8_t)(start_bus() && write_byte((uint8_t)(address << 1)) &&
                           write_byte(reg) && start_bus() &&
                           write_byte((uint8_t)((address << 1) | 1u)));
    while (ok && n)
    {
        --n;
        ok = read_byte(p++, (uint8_t)(n == 0u));
    }
    return (uint8_t)(stop_bus() && ok);
}

uint8_t BSP_MPU6050_Init(void)
{
    GPIO_InitTypeDef g;
    unsigned i;
    uint8_t v;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RELEASE(SDA | SCL);
    g.GPIO_Mode = GPIO_Mode_Out_OD;
    g.GPIO_Speed = GPIO_Speed_2MHz;
    g.GPIO_Pin = SCL | SDA;
    GPIO_Init(GPIOB, &g);

    /* MCU 单独复位时，从机可能仍在发送数据，最多补齐九个时钟。 */
    for (i = 0u; i < 9u && !LEVEL(SDA); ++i)
    {
        LOW(SCL);
        pause_bus();
        if (!raise_clock()) { return 0u; }
    }
    if (!stop_bus()) { return 0u; }
    for (address = 0x68u; address <= 0x69u; ++address)
    {
        if (read_regs(REG_ID, &v, 1u) && v == 0x68u) { break; }
    }
    if (address > 0x69u || !write_reg(REG_POWER, 0x80u)) { return 0u; }
    vTaskDelay(pdMS_TO_TICKS(100u));
    /* 内部时钟，禁用陀螺仪；10 Hz 低通，1 kHz / 10 = 100 Hz。
     * 主机每 20 ms 取最新一帧，轮询 DATA_RDY，不接 INT。 */
    if (!write_reg(REG_POWER, 0x00u) || !write_reg(REG_PWR2, 0x07u) ||
        !write_reg(REG_FILTER, 5u) || !write_reg(REG_DIV, 9u) ||
        !write_reg(REG_ACCEL, 0x08u) || !write_reg(REG_IRQ_EN, 1u))
    { return 0u; }
    vTaskDelay(pdMS_TO_TICKS(50u));
    return (uint8_t)(read_regs(REG_POWER, &v, 1u) && !(v & 0x40u) &&
                     read_regs(REG_ACCEL, &v, 1u) && v == 0x08u);
}

uint8_t BSP_MPU6050_Read(int16_t xyz[3])
{
    uint8_t b[7];
    unsigned i;
    /* 从 INT_STATUS 连读到 ACCEL_ZOUT_L，避免跨帧拆读。 */
    if (!read_regs(REG_STATUS, b, sizeof(b)) || !(b[0] & 1u) || b[0] == 0xFFu)
    { return 0u; }
    for (i = 0u; i < 3u; ++i)
    {
        xyz[i] = (int16_t)(((uint16_t)b[2u*i + 1u] << 8) | b[2u*i + 2u]);
    }
    return 1u;
}
