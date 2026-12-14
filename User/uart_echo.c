/* =========================================================================
 * uart_echo.c   独立串口回响实验（standalone USART echo demo, char 型）
 *
 * 【这是什么】
 *   一个自包含的、只做"串口回响"的小实验：电脑串口助手发来一个字节，
 *   板子原样发回同一个字节。没有 LED、没有按键、没有蜂鸣器、没有 SOS，
 *   也没有上电提示 —— 功能只有回响。
 *
 * 【本版要求：用 char 型实现】
 *   接收缓冲区、发送缓冲区、入队/出队参数、中断与主循环里的临时变量
 *   全部用 char（而不是 unsigned char / uint8_t）。
 *   >>> 关键坑 <<<：char 到底是有符号还是无符号，由编译器决定
 *   （ARMCC 默认无符号，PC gcc 默认有符号）。若把 char 直接扩成 16 位
 *   写进 USART_DR，0x80~0xFF 在"有符号 char"下会变成 0xFF80~0xFFFF。
 *   所以本文件在与硬件寄存器交互的两处边界，一律先经 (unsigned char)
 *   按字节截断/还原，保证 0x00~0xFF 全范围按位不变地回显。
 *
 * 【为什么独立】
 *   本文件自带 main() 与 USART1_IRQHandler()，是一个完整的可独立编译的
 *   固件工程（单文件 + 固件库 + 启动文件）。它不 include、不调用、不修改
 *   app_config.h / bsp.c / mod_* 等中断控灯工程的任何文件。
 *   >>> 不要把它加进主 Keil 工程的 USER 组 <<<
 *   加了会与主工程的 main.c、bsp.c 里的 main / 中断向量重复定义。
 *   它单独编译出自己的 Hex_UartEcho.hex，不影响 Hex_Engineered.hex。
 *
 * 【硬件】STM32F103，USART1：PA9 = TX，PA10 = RX
 *   野火指南者板载 CH340 USB 转串口即接在该口。
 *   串口助手设置：115200、8 数据位、1 停止位、无校验、无流控。
 *
 * 【工程化做法】
 *   - 配置集中在下面的"配置段"宏里，换串口 / 换引脚 / 换波特率只改这里
 *   - 收、发各一个环形缓冲：RXNE 中断只负责把字节放进接收队列，
 *     TXE 中断只负责把发送队列里的字节写进 DR，中断里绝不原地等待
 *   - 单生产者 / 单消费者环形队列，volatile 索引，无需互斥锁；
 *     队列满时丢弃新字节（宁可丢一个，也绝不让中断卡住）
 *   - UART_Echo_Task() 在主循环里做"取出 -> 放回"，每轮限量处理，
 *     不阻塞、不独占 CPU
 *
 * 【独立编译命令】（在 D:\gongchengmoban\Demo_Code 下，ARMCC V5）
 *   armcc --c90 --cpu Cortex-M3 -DSTM32F10X_HD -DUSE_STDPERIPH_DRIVER ^
 *     -I Libraries\CMSIS -I Libraries\FWlib\inc -I User ^
 *     -c User\uart_echo.c -o uart_echo.o
 *   再与 stm32f10x_gpio.c / stm32f10x_rcc.c / stm32f10x_usart.c / misc.c /
 *   system_stm32f10x.c / core_cm3.c / startup_stm32f10x_hd.s 一起链接，
 *   --ro_base 0x08000000 --rw_base 0x20000000，fromelf --i32 生成 hex。
 *   （本次已按此命令编译好 Output\Hex_UartEcho.hex，可直接烧录）
 *
 * 【注意】若换用 USART2/3，除了改配置段，还要把文件末尾的 ISR 名字
 *   USART1_IRQHandler 改成对应的 XXX_IRQHandler，并同步改 ECHO_IRQn。
 * ========================================================================= */

#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_usart.h"
#include "misc.h"

/* ---------------- 配置段：只改这里 ---------------- */
#define ECHO_USART          USART1
#define ECHO_BAUDRATE       115200u
#define ECHO_GPIO_PORT      GPIOA
#define ECHO_TX_PIN         GPIO_Pin_9
#define ECHO_RX_PIN         GPIO_Pin_10
#define ECHO_GPIO_RCC       RCC_APB2Periph_GPIOA
#define ECHO_USART_RCC      RCC_APB2Periph_USART1
#define ECHO_IRQn           USART1_IRQn
#define ECHO_NVIC_PRE       1u
#define ECHO_NVIC_SUB       1u

#define ECHO_BUF_SIZE       64u     /* 收 / 发环形缓冲各 64 个 char */
#define ECHO_MAX_PER_TICK   8u      /* 每轮主循环最多回显几个字节 */

/* ---------------- 环形缓冲（数据一律 char 型） ----------------
 * 索引是下标不是数据，仍用 unsigned short；只有"装字节"的地方用 char。 */
typedef struct
{
    volatile char           buf[ECHO_BUF_SIZE];
    volatile unsigned short head;   /* 写入端 */
    volatile unsigned short tail;   /* 读出端 */
} EchoRing_t;

static EchoRing_t s_rx;
static EchoRing_t s_tx;

static unsigned short Echo_RingNext(unsigned short i)
{
    i++;
    if (i >= (unsigned short)ECHO_BUF_SIZE)
    {
        i = 0u;
    }
    return i;
}

static unsigned char Echo_RingPush(EchoRing_t *r, char ch)
{
    unsigned short next = Echo_RingNext(r->head);

    if (next == r->tail)            /* 满：丢弃新字节，绝不等待 */
    {
        return 0u;
    }
    r->buf[r->head] = ch;          /* char 存 char，不做任何数值转换 */
    r->head = next;
    return 1u;
}

static unsigned char Echo_RingPop(EchoRing_t *r, char *ch)
{
    if (r->tail == r->head)         /* 空 */
    {
        return 0u;
    }
    *ch = r->buf[r->tail];         /* 原样取出 */
    r->tail = Echo_RingNext(r->tail);
    return 1u;
}

/* ---------------- 硬件初始化（唯一调用库函数的地方） ---------------- */
void UART_Echo_Init(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef uart;
    NVIC_InitTypeDef  nvic;

    s_rx.head = 0u;
    s_rx.tail = 0u;
    s_tx.head = 0u;
    s_tx.tail = 0u;

    RCC_APB2PeriphClockCmd((uint32_t)(ECHO_GPIO_RCC | ECHO_USART_RCC), ENABLE);

    /* PA9 = USART1_TX：复用推挽输出 */
    gpio.GPIO_Pin   = ECHO_TX_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(ECHO_GPIO_PORT, &gpio);

    /* PA10 = USART1_RX：浮空输入 */
    gpio.GPIO_Pin  = ECHO_RX_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    GPIO_Init(ECHO_GPIO_PORT, &gpio);

    uart.USART_BaudRate            = ECHO_BAUDRATE;
    uart.USART_WordLength          = USART_WordLength_8b;
    uart.USART_StopBits            = USART_StopBits_1;
    uart.USART_Parity              = USART_Parity_No;
    uart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    uart.USART_Mode                = (uint16_t)(USART_Mode_Rx | USART_Mode_Tx);
    USART_Init(ECHO_USART, &uart);

    nvic.NVIC_IRQChannel                    = ECHO_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = ECHO_NVIC_PRE;
    nvic.NVIC_IRQChannelSubPriority        = ECHO_NVIC_SUB;
    nvic.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&nvic);

    USART_ITConfig(ECHO_USART, USART_IT_RXNE, ENABLE);   /* 只开接收中断 */
    USART_Cmd(ECHO_USART, ENABLE);
}

/* ---------------- 主循环任务：非阻塞回响 ---------------- */
void UART_Echo_Task(void)
{
    char          ch;               /* 数据用 char 型 */
    unsigned char n = 0u;           /* 计数器不是串口数据，用无符号避免符号性干扰 */

    while (n < (unsigned char)ECHO_MAX_PER_TICK &&
           Echo_RingPop(&s_rx, &ch) != 0u)
    {
        (void)Echo_RingPush(&s_tx, ch);     /* 原样放回发送队列 */
        n++;
    }

    if (n != 0u)
    {
        /* 队空时 TXE 中断会把自己关掉；下一批数据到达必须再打开，
         * 否则字节会一直卡在发送队列里。 */
        USART_ITConfig(ECHO_USART, USART_IT_TXE, ENABLE);
    }
}

/* ---------------- 程序入口 ---------------- */
int main(void)
{
    UART_Echo_Init();

    for (;;)
    {
        UART_Echo_Task();
    }
}

/* ---------------- USART1 中断：只搬运数据，不做业务、不等待 ---------------- */
void USART1_IRQHandler(void)
{
    char ch;

    if (USART_GetITStatus(ECHO_USART, USART_IT_RXNE) != RESET)
    {
        /* 读 DR 会自动清 RXNE 标志。
         * 先截成 unsigned char 只取低 8 位，再存进 char：字节按位不变，
         * 不依赖 char 是否有符号。 */
        ch = (char)(unsigned char)USART_ReceiveData(ECHO_USART);
        (void)Echo_RingPush(&s_rx, ch);
    }

    if (USART_GetITStatus(ECHO_USART, USART_IT_TXE) != RESET)
    {
        if (Echo_RingPop(&s_tx, &ch) != 0u)
        {
            /* 先还原成 unsigned char 再扩成 16 位：高字节必为 0。
             * 若直接写 (uint16_t)ch，有符号 char 会把 0xAA 变成 0xFFAA。 */
            USART_SendData(ECHO_USART, (uint16_t)(unsigned char)ch);
        }
        else
        {
            USART_ITConfig(ECHO_USART, USART_IT_TXE, DISABLE);
        }
    }
}
