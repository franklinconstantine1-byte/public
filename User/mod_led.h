#ifndef MOD_LED_H
#define MOD_LED_H

/* =========================================================================
 * mod_led.h  RGB 七色闪烁模块
 *
 * 七色 = 红绿蓝三原色 + 两两组合 + 全亮，顺序与原版一致：
 *   红 -> 绿 -> 蓝 -> 黄 -> 青 -> 紫 -> 白
 * 每色亮 400ms、灭 100ms 形成闪烁；停止时全灭。
 * 纯状态机 + 统一时基，不含任何 delay，可与 SOS 同时运行。
 * ========================================================================= */

#include <stdint.h>

#define MOD_LED_COLOR_COUNT  7u

void            MOD_LED_Init(void);
void            MOD_LED_Task(void);      /* 主循环每轮调用，非阻塞 */
void            MOD_LED_Start(void);
void            MOD_LED_Stop(void);
unsigned char   MOD_LED_IsRunning(void);

/* 手动静态色接口：供 mod_key_irq 这类"中断按键控灯"模块使用。
 * 与七色闪烁互斥共用同一组 LED 硬件，由本模块统一仲裁：
 *   ManualSet / ManualOff -> 闪烁自动让出；MOD_LED_Start -> 手动色自动让出。
 * 颜色表仍是模块内部数据，调用方只需给下标，不需要知道引脚。 */
void            MOD_LED_ManualSet(unsigned char colorIndex);  /* 0..6 */
void            MOD_LED_ManualOff(void);

#endif /* MOD_LED_H */
