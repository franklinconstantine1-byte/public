#ifndef MOD_IRQ_CTRL_H
#define MOD_IRQ_CTRL_H

/* =========================================================================
 * mod_irq_ctrl.h  外部中断控制模块：K1 控灯 + K2 控蜂鸣器
 *
 * 两个按键走 EXTI 外部中断，各自驱动一路独立的硬件：
 *   K1 (PA0 / EXTI0)   -> LED：按一次切到下一种颜色，7 色后第 8 次熄灭，循环
 *   K2 (PC13 / EXTI13) -> 蜂鸣器：按一次开始 SOS 报警，再按一次停止静音
 *
 * 工程化约定（与原有模块完全一致）：
 *   Init() / Task() 统一接口；Task 非阻塞，主循环每轮调用一次。
 *   中断服务程序在 bsp.c，只清标志 + 置事件位；
 *   20ms 消抖与决策在本模块 Task，输出分别交给 mod_led / mod_sos。
 *   本文件不直接操作 GPIO、不含任何 delay，因此不打断其他模块。
 *
 * 互不干扰的两层保证：
 *   1) 事件层：K1 / K2 事件位独立，同一轮两个 if 都能处理，无 else 互斥；
 *   2) 硬件层：LED = PB0/PB1/PB5，蜂鸣器 = PA8，两者不共用 IO，
 *      且各自只由 mod_led / mod_sos 一个"主人"写入，可同时工作。
 * ========================================================================= */

#include <stdint.h>

void            MOD_IrqCtrl_Init(void);
void            MOD_IrqCtrl_Task(void);      /* 主循环每轮调用，非阻塞 */

#endif /* MOD_IRQ_CTRL_H */
