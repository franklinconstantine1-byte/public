#ifndef __BUZZER_H
#define __BUZZER_H

#include "stm32f10x.h"

// 蜂鸣器连接在 PA8（野火指南者原理图：BEEP -> PA8 -> R19(1K) -> Q4 S8050(NPN) -> 蜂鸣器 -> 3V3）
#define BUZZER_PORT    GPIOA
#define BUZZER_PIN     GPIO_Pin_8
#define BUZZER_RCC     RCC_APB2Periph_GPIOA

// 有效电平：1 = 高电平响（Q4 是 S8050 NPN，PA8 输出高电平时三极管导通）
#define BUZZER_ACTIVE_LEVEL    1

void Buzzer_Init(void);      // 蜂鸣器初始化
void Buzzer_On(void);        // 蜂鸣器响
void Buzzer_Off(void);       // 蜂鸣器停
void Buzzer_Beep(uint8_t times, uint16_t ms);  // 响 times 次，每次 ms 毫秒

#endif
