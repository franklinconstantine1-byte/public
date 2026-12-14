#ifndef MOD_UART_ECHO_H
#define MOD_UART_ECHO_H

/* =========================================================================
 * mod_uart_echo.h  串口回响模块（echo）
 *
 * 电脑串口助手发来的每个字节，原样回发回去。
 *
 * 工程化约定（与原有模块完全一致）：
 *   Init() / Task() 统一接口；Task 非阻塞，主循环每轮调用一次。
 *   硬件层 bsp.c 负责 USART1 初始化与收发中断，只投递字节；
 *   本模块只做"取一个字节 -> 放回发送队列"这一件业务。
 *   不碰 GPIO、不碰串口寄存器、不含任何 delay，因此不干扰其他模块。
 *
 * 为什么不会互相干扰：
 *   USART1 用 PA9 / PA10，LED 用 PB0/PB1/PB5，蜂鸣器用 PA8，
 *   按键用 PA0 / PC13 —— 引脚全部不重叠；
 *   收、发都在中断里按字节搬运，主循环每轮最多处理
 *   UART_ECHO_MAX_PER_TICK 个字节，跑完立刻让出 CPU。
 * ========================================================================= */

#include <stdint.h>

void            MOD_UartEcho_Init(void);
void            MOD_UartEcho_Task(void);     /* 主循环每轮调用，非阻塞 */

#endif /* MOD_UART_ECHO_H */
