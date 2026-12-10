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

#endif /* BSP_H */
