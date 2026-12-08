#ifndef __DELAY_H
#define __DELAY_H

#include "stm32f10x.h"

void Delay_Init(void);     // 延时初始化（SysTick）
void Delay_Ms(uint32_t ms); // 毫秒延时
void Delay_Us(uint32_t us); // 微秒延时

#endif
