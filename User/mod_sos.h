#ifndef MOD_SOS_H
#define MOD_SOS_H

/* =========================================================================
 * mod_sos.h  SOS 蜂鸣器报警模块
 *
 * 摩尔斯码 SOS：S = ...  O = ---  S = ...，循环播放。
 * 短 200ms / 长 600ms / 符号间隔 200ms / 字母间隔 600ms /
 * 两轮之间静音 1200ms；停止时静音。
 * 纯状态机 + 统一时基，不含任何 delay，可与 LED 同时运行。
 * ========================================================================= */

#include <stdint.h>

void            MOD_SOS_Init(void);
void            MOD_SOS_Task(void);      /* 主循环每轮调用，非阻塞 */
void            MOD_SOS_Start(void);
void            MOD_SOS_Stop(void);
unsigned char   MOD_SOS_IsRunning(void);

#endif /* MOD_SOS_H */
