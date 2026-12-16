#include "mod_dht11.h"
#include "bsp_dht11.h"
#include "bsp.h"
#include "bsp_uart.h"
#include "app_config.h"

/* =========================================================================
 * mod_dht11.c  DHT11 温湿度采集与串口上报业务层
 *
 * 只做业务：按 2s 节流发起采样、解析温湿度、格式化文本并通过
 * bsp_uart 的逐字节接口打印。引脚与单总线时序都在 bsp_dht11.c。
 *
 * 采样策略（对照 DHT11 说明书 5.1 节注意事项）：
 *   - 通信最小间隔 2s，传感器上电后需等 2s 才稳定；
 *   - 每次通信读出的实际是"上一次通信时"采集的数据，本次通信结束时
 *     传感器才重新采集；
 *   - 因此：上电先空等 2s；此后每次"读"都触发一次新采集，隔 2s 读
 *     第二次时拿到的才是实时值。本模块用一个"预热读"阶段实现：
 *     第 1 次读仅用于触发采集，隔 2s 第 2 次读才解析打印，之后每 2s
 *     循环，始终打印上一次触发的采集结果，等效连续读取实时值。
 *
 * 非阻塞约定：Task() 每轮只检查一次"采样时刻是否到达"，到点才执行
 *   一次阻塞约 4ms 的读取 + 打印；其余轮次立即返回，不占用 CPU。
 * ========================================================================= */

/* 上报文本缓冲区：固定长度。温度 -20~60℃，湿度 5~95%RH，整数 2 位 +
 * 1 位小数，整行不足 48 字节，留足余量并做边界保护。 */
#define DHT11_LINE_LEN  48u

typedef struct
{
    uint32_t      nextSample;   /* 下次采样时刻（ms 时基） */
    unsigned char pending;      /* 是否已触发一次采集、等待读第二次 */
} DHT11Ctx_t;

static DHT11Ctx_t s_dht11;

/* 把无符号字节按十进制拆成字符串，返回写了多少个字符。
 * 不依赖 sprintf / 浮点，节省栈与 flash，且不引入 printf 库。 */
static unsigned char DHT11_Utoa(uint8_t val, char *dst)
{
    unsigned char n = 0u;
    uint8_t       d;

    if (val >= 100u)
    {
        d = (uint8_t)(val / 100u);
        dst[n++] = (char)('0' + d);
        val = (uint8_t)(val - (uint8_t)(d * 100u));
    }
    if (val >= 10u || n != 0u)
    {
        d = (uint8_t)(val / 10u);
        dst[n++] = (char)('0' + d);
        val = (uint8_t)(val - (uint8_t)(d * 10u));
    }
    dst[n++] = (char)('0' + val);
    dst[n]   = '\0';
    return n;
}

/* 打印一行 "\r\n" 结尾的文本（逐字节入发送队列，非阻塞） */
static void DHT11_PrintLine(const char *s)
{
    while (*s != '\0')
    {
        BSP_Uart1_Write((uint8_t)(*s));
        s++;
    }
    BSP_Uart1_Write((uint8_t)'\r');
    BSP_Uart1_Write((uint8_t)'\n');
}

/* 向 line 追加一个字符，带边界保护：越界则不再写入，返回是否成功。
 * 防止异常数据导致数组越界（健壮性加固）。 */
static unsigned char DHT11_PutChar(char *line, uint8_t *idx, char c)
{
    if (*idx >= (uint8_t)(DHT11_LINE_LEN - 1u))
    {
        return 0u;               /* 缓冲区将满，拒绝写入 */
    }
    line[*idx] = c;
    (*idx)++;
    return 1u;
}

/* 向 line 追加一串十进制数字，带边界保护 */
static void DHT11_PutU8(char *line, uint8_t *idx, uint8_t val)
{
    char          tmp[4];
    unsigned char n = DHT11_Utoa(val, tmp);
    unsigned char k;

    for (k = 0u; k < n; k++)
    {
        if (DHT11_PutChar(line, idx, tmp[k]) == 0u)
        {
            break;
        }
    }
}

/* 格式化一行 "Humidity=xx.x%RH  Temperature=xx.xC" 并打印。
 * DHT11 的小数部分恒为 0（硬件精度 1℃/1%RH），如实带上整数显示。 */
static void DHT11_Report(const DHT11_Raw_t *raw)
{
    char    line[DHT11_LINE_LEN];
    uint8_t i = 0u;
    uint8_t humI, humF, tmpI, tmpF;
    uint8_t neg;
    const char *p;

    /* 湿度：高 8 位整数，低 8 位小数 */
    humI = raw->data[0];
    humF = raw->data[1];

    /* 温度：高 8 位整数；低 8 位 Bit7 为符号位，其余为小数 */
    tmpI = raw->data[2];
    neg  = (uint8_t)((raw->data[3] >> 7) & 0x01u);
    tmpF = (uint8_t)(raw->data[3] & 0x7Fu);

    p = "Humidity=";
    while (*p != '\0') { (void)DHT11_PutChar(line, &i, *p); p++; }
    DHT11_PutU8(line, &i, humI);
    (void)DHT11_PutChar(line, &i, '.');
    DHT11_PutU8(line, &i, humF);
    p = "%RH  Temperature=";
    while (*p != '\0') { (void)DHT11_PutChar(line, &i, *p); p++; }
    if (neg != 0u)
    {
        (void)DHT11_PutChar(line, &i, '-');
    }
    DHT11_PutU8(line, &i, tmpI);
    (void)DHT11_PutChar(line, &i, '.');
    DHT11_PutU8(line, &i, tmpF);
    (void)DHT11_PutChar(line, &i, 'C');

    /* 收尾：确保字符串以 '\0' 结束（即使被边界截断也安全） */
    if (i >= (uint8_t)(DHT11_LINE_LEN - 1u))
    {
        i = (uint8_t)(DHT11_LINE_LEN - 1u);
    }
    line[i] = '\0';

    DHT11_PrintLine(line);
}

void MOD_DHT11_Init(void)
{
    s_dht11.nextSample = 0u;
    s_dht11.pending    = 0u;

    BSP_DHT11_Init();

    /* 上电后传感器需 >=2s 初始化；把首次采样安排到 2s 之后 */
    s_dht11.nextSample = BSP_GetTick() + DHT11_SAMPLE_MS;

    /* 上电自检：打印一行，用于定位"串口是否工作 / 主循环是否跑起来"。
     * 烧录后若调试助手看不到这行，说明串口链路或主循环有问题，与 DHT11 无关。 */
    DHT11_PrintLine("DHT11: init ok, wait 2s...");
}

void MOD_DHT11_Task(void)
{
    DHT11_Raw_t    raw;
    DHT11_Result_t rc;

    if (!BSP_TimeReached(s_dht11.nextSample))
    {
        return;                     /* 采样时刻未到，立即让出 CPU */
    }

    rc = BSP_DHT11_Read(&raw);      /* 阻塞约 4ms 的单总线通信 */

    if (rc == DHT11_OK)
    {
        if (s_dht11.pending == 0u)
        {
            /* 第一次成功：仅触发采集，隔 2s 读第二次得实时值 */
            s_dht11.pending = 1u;
        }
        else
        {
            /* 第二次成功：解析并打印实时温湿度，然后复位流程 */
            DHT11_Report(&raw);
            s_dht11.pending = 0u;
        }
    }
    else if (rc == DHT11_ERR_CHECKSUM)
    {
        /* 校验错误：数据不可信，丢弃，等待下一轮（不打印噪声） */
        DHT11_PrintLine("DHT11: checksum error");
        s_dht11.pending = 0u;
    }
    else
    {
        /* 无应答：提示断线 / 未上电 / 间隔不足，避免静默失败 */
        DHT11_PrintLine("DHT11: no response");
        s_dht11.pending = 0u;
    }

    s_dht11.nextSample = BSP_GetTick() + DHT11_SAMPLE_MS;
}
