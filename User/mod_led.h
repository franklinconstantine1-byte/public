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

void            MOD_LED_Init(void);
void            MOD_LED_Task(void);      /* 主循环每轮调用，非阻塞 */
void            MOD_LED_Start(void);
void            MOD_LED_Stop(void);
unsigned char   MOD_LED_IsRunning(void);

#endif /* MOD_LED_H */
