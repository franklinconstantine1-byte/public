#ifndef MOD_KEY_IRQ_H
#define MOD_KEY_IRQ_H

/* =========================================================================
 * mod_key_irq.h  外部中断按键控灯模块（新增功能文件）
 *
 * 两个按键通过 EXTI 外部中断控制 RGB LED：
 *   K1 (PA0 / EXTI0)   -> 按一次切换到下一种颜色，7 色循环
 *   K2 (PC13 / EXTI13) -> 按一次熄灭 LED
 *
 * 工程化约定（与原有模块完全一致）：
 *   Init() / Task() 统一接口；Task 非阻塞，主循环每轮调用一次。
 *   中断服务程序在 bsp.c，只置事件位；消抖、决策、LED 输出都在本模块 Task。
 *   不直接碰 GPIO，LED 通过 mod_led 的 Manual 接口输出，避免抢硬件。
 *   与七色闪烁互斥：ManualSet 会停掉闪烁并接管；MOD_LED_Start 会接管回来。
 * ========================================================================= */

#include <stdint.h>

void            MOD_KeyIrq_Init(void);
void            MOD_KeyIrq_Task(void);      /* 主循环每轮调用，非阻塞 */

#endif /* MOD_KEY_IRQ_H */
