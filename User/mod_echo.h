#ifndef MOD_ECHO_H
#define MOD_ECHO_H

/* =========================================================================
 * mod_echo.h  串口回显模块
 *
 * 功能单一：收到一个字节 -> 原样发回同一个字节。
 * 与 mod_led / mod_sos 平级，是主工程里的一个普通功能模块：
 *   - Init() 初始化串口；Task() 每轮非阻塞地"取出 -> 放回"。
 *   - 每轮限量处理 UART1_MAX_PER_TASK 个字节，不阻塞、不独占 CPU，
 *     可与按键、灯、蜂鸣器同时运行。
 * ========================================================================= */

#include <stdint.h>

void MOD_Echo_Init(void);
void MOD_Echo_Task(void);      /* 主循环每轮调用，非阻塞 */

#endif /* MOD_ECHO_H */
