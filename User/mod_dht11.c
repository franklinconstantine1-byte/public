#include "mod_dht11.h"
#include "bsp_dht11.h"
#include "bsp_uart.h"
#include "app_config.h"
#include "mod_display.h"

/* 通信节奏由 vTaskDHT11 负责。首帧触发采集，此后每个有效帧均上报。 */
/* 上报文本缓冲区：固定长度。温度 -20~60℃，湿度 5~95%RH，整数 2 位 +
 * 1 位小数，整行不足 48 字节，留足余量并做边界保护。 */
#define DHT11_LINE_LEN  48u

static uint8_t s_primed;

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
 * 分别输出整数位和小数位。 */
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
    s_primed = 0u;
    BSP_DHT11_Init();
    DHT11_PrintLine("DHT11: EXTI6 v2, wait 4s...");
}

void MOD_DHT11_Task(void)
{
    DHT11_Raw_t raw;
    DHT11_Result_t rc = BSP_DHT11_Read(&raw);

    /* 屏幕仅消费已校验的快照，绝不发起第二次读总线。 */
    MOD_Display_Sample(rc, rc == DHT11_OK ? &raw : 0, s_primed);
    switch (rc)
    {
    case DHT11_OK:
        /* 只在启动时预读一次。首帧可能是上次通信留下的数据。 */
        if (s_primed == 0u)
        {
            s_primed = 1u;
            DHT11_PrintLine("DHT11: first frame OK");
        }
        else
        {
            DHT11_Report(&raw);
        }
        break;
    case DHT11_ERR_NO_ACK:
        DHT11_PrintLine("DHT11: no response (no ACK edge)");
        break;
    case DHT11_ERR_BUS_LOW:
        DHT11_PrintLine("DHT11: bus stuck low");
        break;
    case DHT11_ERR_START:
        DHT11_PrintLine("DHT11: start timing / DWT error");
        break;
    case DHT11_ERR_ACK_TIMING:
        DHT11_PrintLine("DHT11: ACK timing error");
        break;
    case DHT11_ERR_INCOMPLETE:
        DHT11_PrintLine("DHT11: incomplete frame");
        break;
    case DHT11_ERR_TIMING:
        DHT11_PrintLine("DHT11: data timing error");
        break;
    case DHT11_ERR_CHECKSUM:
        DHT11_PrintLine("DHT11: checksum error");
        break;
    default:
        DHT11_PrintLine("DHT11: driver argument error");
        break;
    }
}
