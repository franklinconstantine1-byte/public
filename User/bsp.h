#ifndef BSP_H
#define BSP_H

/* =========================================================================
 * bsp.h  硬件抽象层接口
 *
 * 上层模块只认识逻辑值："点亮某颜色"、"响/静音"、"键是否按下"。
 * 引脚极性、库函数、时钟配置全部封装在 bsp.c，模块层不碰硬件。
 * ========================================================================= */

#include <stdint.h>
#include "app_config.h"

void            BSP_Init(void);
uint32_t        BSP_GetTick(void);

/* 与原版 Time_Reached 语义一致：无符号回绕安全，判断时刻 t 是否已到达 */
unsigned char   BSP_TimeReached(uint32_t t);

/* onMask 中为 1 的位对应要点亮的颜色引脚 */
void            BSP_LED_SetColor(uint16_t onMask);
void            BSP_LED_AllOff(void);
void            BSP_BeepOn(void);
void            BSP_BeepOff(void);

/* 返回 1 = 按下 */
unsigned char   BSP_Key1_IsPressed(void);
unsigned char   BSP_Key2_IsPressed(void);

/* ---------------- 外部中断按键（硬件层只投递事件，不做业务） ----------------
 * 中断服务程序里只清标志 + 置事件位；消抖、决策、LED 输出全在模块层。 */
#define BSP_KEYIRQ_EVT_K1   0x01u
#define BSP_KEYIRQ_EVT_K2   0x02u

void            BSP_KeyIrq_Init(void);
unsigned char   BSP_KeyIrq_FetchEvents(void);  /* 原子取走并清零事件位 */

/* ---------------- 串口（硬件层只做收发投递，不做回响业务） ----------------
 * RXNE 中断把收到的字节放进环形缓冲，主循环用 TryGet 取走；
 * 发送也走环形缓冲 + TXE 中断，主循环只 TryPut，绝不原地等 TXE。 */
void            BSP_USART_Init(void);
unsigned char   BSP_USART_TryGetChar(unsigned char *ch);  /* 1 = 取到一个字节 */
unsigned char   BSP_USART_TryPutChar(unsigned char ch);   /* 1 = 成功放入发送队列 */

#endif /* BSP_H */
