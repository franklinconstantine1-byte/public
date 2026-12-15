#ifndef BSP_UART_H
#define BSP_UART_H

/* =========================================================================
 * bsp_uart.h  USART1 串口硬件抽象层接口
 *
 * 与 bsp.c 平级：本文件是唯一直接操作 USART1 / 相关 GPIO / NVIC 的地方。
 * 上层 mod_echo.c 只通过这里的非阻塞接口收发，不感知寄存器细节。
 *
 * 中断服务程序 USART1_IRQHandler 定义在 bsp_uart.c：
 *   只搬运数据、清错误标志，不做业务、不原地等待。
 * ========================================================================= */

#include <stdint.h>

void          BSP_Uart1_Init(void);

/* 非阻塞收一个字节：收到返回 1，没数据返回 0 */
unsigned char BSP_Uart1_TryRead(uint8_t *byte);

/* 发一个字节：把数据放入发送队列并打开 TXE 中断，不原地等待 */
void          BSP_Uart1_Write(uint8_t byte);

/* 调试计数：可读的丢包 / 错误统计（供 Watch 窗口观察） */
uint32_t      BSP_Uart1_GetRxDropped(void);
uint32_t      BSP_Uart1_GetTxDropped(void);
uint32_t      BSP_Uart1_GetRxErrors(void);

#endif /* BSP_UART_H */
