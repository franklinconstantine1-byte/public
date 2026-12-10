#ifndef MOD_KEY_H
#define MOD_KEY_H

/* =========================================================================
 * mod_key.h  按键模块 K1 / K2
 *
 * 20ms 软件消抖 + 边沿检测，返回位掩码事件。
 * 两个通道完全独立，同时按下时可在同一轮各自产生事件、互不干扰。
 * ========================================================================= */

#include <stdint.h>
#include "bsp.h"

typedef uint8_t KeyEvt_t;

#define KEY_EVT_NONE    0u
#define KEY_EVT_K1      (1u << 0)
#define KEY_EVT_K2      (1u << 1)

void      MOD_Key_Init(void);

/* 主循环每轮调用一次，不等待；返回 KEY_EVT_K1 / KEY_EVT_K2 的位或 */
KeyEvt_t  MOD_Key_Scan(void);

#endif /* MOD_KEY_H */
