#include "mod_uart_echo.h"
#include "bsp.h"

/* =========================================================================
 * mod_uart_echo.c  串口回响（echo）
 *
 * 分层：bsp.c（USART1 中断 + 环形缓冲） -> 本文件（回响决策）
 * 收到的字节原样放回发送队列，由 TXE 中断逐个发出去。
 * 不区分字符、不等待行结束、不转换 \r\n —— 严格的"收到什么回什么"。
 * ========================================================================= */

/* 上电提示：打开串口助手能立刻看到板子已就绪。
 * 不想要的话，把这个数组和 Init 里的 for 循环一起删掉即可。 */
static const char BOOT_MSG[] = "USART1 echo ready\r\n";

void MOD_UartEcho_Init(void)
{
    unsigned short i;

    BSP_USART_Init();       /* 硬件层：GPIO / USART / NVIC / 中断使能 */

    for (i = 0u; BOOT_MSG[i] != '\0'; i++)
    {
        (void)BSP_USART_TryPutChar((unsigned char)BOOT_MSG[i]);
    }
}

void MOD_UartEcho_Task(void)
{
    unsigned char ch;
    unsigned char n = 0u;

    /* 每轮限量处理：即使一次涌进来很多字节，也不会长时间占用主循环，
     * 灯、蜂鸣器、按键的 Task 照常能被调度到。剩下的字节下轮继续。 */
    while (n < (unsigned char)UART_ECHO_MAX_PER_TICK &&
           BSP_USART_TryGetChar(&ch) != 0u)
    {
        (void)BSP_USART_TryPutChar(ch);     /* 原样回显 */
        n++;
    }
}
