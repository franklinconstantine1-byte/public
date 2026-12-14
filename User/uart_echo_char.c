/* =========================================================================
 * uart_echo_char.c   独立 char 型串口回显（轮询方式，standalone）
 *
 * 与本目录 uart_echo.c 并存：保留原文件，互不引用、互不修改。
 * 自带 main()，是一个可独立编译的单文件固件：
 *   STM32F103 + 标准外设库 + ARMCC5 (--c90)，USART1 PA9/PA10，
 *   115200 / 8 数据位 / 1 停止位 / 无校验 / 无流控。
 *
 * 【功能】只做一件事：收到一个字节 -> 原样发回同一个字节。
 *   不使用中断、不使用环形缓冲、无上电提示、不输出任何其它内容。
 *   采用最简洁的轮询：等 RXNE 收，等 TXE 发。
 *
 * 【char 型与 0x00~0xFF 全范围按位不变的关键】
 *   收到的字节用"普通 char"保存。char 是否有符号由编译器决定
 *   （ARMCC5 默认无符号，PC gcc 默认有符号）。若把 char 直接扩宽到
 *   16 位写进 USART_DR，有符号 char 下 0x80~0xFF 会变成 0xFF80~0xFFFF。
 *   因此两处硬件边界都先经 (unsigned char) 按字节还原：
 *     接收  ch = (char)(unsigned char)USART_ReceiveData(...);
 *     发送  USART_SendData(..., (uint16_t)(unsigned char)ch);
 *   高字节恒为 0，0x00~0xFF 按位原样回显，不依赖 char 的符号性。
 *
 * 【注意】本文件自带 main()，不要加进主 Keil 工程的 USER 组，
 *   否则会与 main.c 里的 main 重复定义。本次仅创建该源文件，
 *   未改动任何工程、配置、路径或已有文件。
 * ========================================================================= */

#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_usart.h"

/* ---------------- 配置段 ---------------- */
#define ECHO_USART        USART1
#define ECHO_BAUDRATE     115200u
#define ECHO_GPIO_PORT    GPIOA
#define ECHO_TX_PIN       GPIO_Pin_9       /* PA9  = USART1_TX */
#define ECHO_RX_PIN       GPIO_Pin_10      /* PA10 = USART1_RX */
#define ECHO_GPIO_RCC     RCC_APB2Periph_GPIOA
#define ECHO_USART_RCC    RCC_APB2Periph_USART1

/* ---------------- 硬件初始化（轮询方式，不配置 NVIC / 中断） ---------------- */
static void UART_EchoChar_Init(void)
{
    GPIO_InitTypeDef  gpio;
    USART_InitTypeDef uart;

    RCC_APB2PeriphClockCmd((uint32_t)(ECHO_GPIO_RCC | ECHO_USART_RCC), ENABLE);

    gpio.GPIO_Pin   = ECHO_TX_PIN;
    gpio.GPIO_Mode  = GPIO_Mode_AF_PP;      /* PA9 复用推挽输出 */
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(ECHO_GPIO_PORT, &gpio);

    gpio.GPIO_Pin  = ECHO_RX_PIN;
    gpio.GPIO_Mode = GPIO_Mode_IN_FLOATING; /* PA10 浮空输入 */
    GPIO_Init(ECHO_GPIO_PORT, &gpio);

    uart.USART_BaudRate            = ECHO_BAUDRATE;
    uart.USART_WordLength          = USART_WordLength_8b;
    uart.USART_StopBits            = USART_StopBits_1;
    uart.USART_Parity              = USART_Parity_No;
    uart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    uart.USART_Mode                = (uint16_t)(USART_Mode_Rx | USART_Mode_Tx);
    USART_Init(ECHO_USART, &uart);

    USART_Cmd(ECHO_USART, ENABLE);
}

/* ---------------- 独立入口：轮询回显 ---------------- */
int main(void)
{
    char ch;    /* 收到的一个字节，用普通 char 保存（C90：块首声明） */

    UART_EchoChar_Init();

    for (;;)
    {
        /* 等收到一个字节：读 DR 会自动清 RXNE。
         * 先截成 unsigned char 取低 8 位，再存进 char，按位不变。 */
        while (USART_GetFlagStatus(ECHO_USART, USART_FLAG_RXNE) == RESET)
        {
            /* 轮询等待 */
        }
        ch = (char)(unsigned char)USART_ReceiveData(ECHO_USART);

        /* 等发送寄存器空：写 DR 会自动清 TXE。
         * 先还原成 unsigned char 再扩成 16 位，高字节必为 0，
         * 保证 0x00~0xFF 原样发回，不受 char 符号性影响。 */
        while (USART_GetFlagStatus(ECHO_USART, USART_FLAG_TXE) == RESET)
        {
            /* 轮询等待 */
        }
        USART_SendData(ECHO_USART, (uint16_t)(unsigned char)ch);
    }
}
