#ifndef APP_CONFIG_H
#define APP_CONFIG_H

/* =========================================================================
 * app_config.h  全局配置层
 *
 * 工程：野火指南者 STM32F103HD + 标准外设库 V3.5 + Keil MDK(ARMCC)
 *       启动文件 SystemInit() 已把 HCLK 配成 72MHz
 *
 * 换板子 / 换极性：只改本文件的宏，下面各模块一行都不用动。
 * 原版 main_k1LED_K2SOS_lib.c 的引脚与时序数值全部原样保留。
 * ========================================================================= */

#include "stm32f10x.h"

/* ---------------- 硬件接线 ---------------- */

/* RGB 共阳极接 3V3：输出低电平点亮、高电平熄灭 */
#define LED_PORT            GPIOB
#define LED_R_PIN           GPIO_Pin_5      /* PB5 红 */
#define LED_G_PIN           GPIO_Pin_0      /* PB0 绿 */
#define LED_B_PIN           GPIO_Pin_1      /* PB1 蓝 */
#define LED_MASK            (GPIO_Pin_0 | GPIO_Pin_1 | GPIO_Pin_5)
#define LED_ACTIVE_LEVEL    0u              /* 点亮时的物理电平：共阳填 0，共阴填 1 */

/* 有源蜂鸣器 PA8 经 NPN 三极管驱动：高电平响 */
#define BEEP_PORT           GPIOA
#define BEEP_PIN            GPIO_Pin_8
#define BEEP_ACTIVE_LEVEL   1u              /* 发声时的物理电平 */

/* 按键：浮空输入 + 外部 4.7K 下拉，按下为高电平 */
#define KEY1_PORT           GPIOA
#define KEY1_PIN            GPIO_Pin_0      /* K1 */
#define KEY2_PORT           GPIOC
#define KEY2_PIN            GPIO_Pin_13     /* K2 */
#define KEY_PRESSED_LEVEL   1u              /* 按下时的物理电平 */

#define APP_GPIO_RCC        (RCC_APB2Periph_GPIOA | \
                             RCC_APB2Periph_GPIOB | \
                             RCC_APB2Periph_GPIOC)

/* ---------------- 外部中断按键（mod_irq_ctrl 模块） ----------------
 * 复用同一组物理按键，PA0 -> EXTI0，PC13 -> EXTI13（EXTI15_10 共用向量）。
 * 按下为高电平，因此用上升沿触发；EXTI / NVIC 的具体配置集中在 bsp.c。
 * 换板子时改这里的端口源、引脚源、中断线与 IRQn 即可。 */
#define KEYIRQ1_PORT_SRC    GPIO_PortSourceGPIOA
#define KEYIRQ1_PIN_SRC     GPIO_PinSource0
#define KEYIRQ1_LINE        EXTI_Line0
#define KEYIRQ1_IRQn        EXTI0_IRQn

#define KEYIRQ2_PORT_SRC    GPIO_PortSourceGPIOC
#define KEYIRQ2_PIN_SRC     GPIO_PinSource13
#define KEYIRQ2_LINE        EXTI_Line13
#define KEYIRQ2_IRQn        EXTI15_10_IRQn

#define KEYIRQ_NVIC_PREEMPTION  1u
#define KEYIRQ_NVIC_SUB         1u

/* ---------------- 时基与行为参数 ---------------- */

/* 按键驱动选择：同一组物理按键只能由一套驱动消费，
 * 否则一次按下会同时触发"轮询事件"和"中断事件"两套逻辑。
 *   0 = 轮询扫描（原 K1 控七色闪烁 / K2 控 SOS）
 *   1 = 外部中断（mod_irq_ctrl：K1 控灯 / K2 控蜂鸣器）
 * 改这个宏即可整体切换，不用改任何 .c 代码。 */
#define APP_KEY_DRIVER      1u

#define TICK_HZ             1000u           /* SysTick 1ms 一次 */
#define DEBOUNCE_MS         20u             /* 按键软件消抖 */

#define LED_ON_MS           400u            /* 每色点亮 */
#define LED_OFF_MS          100u            /* 颜色之间的熄灭闪烁 */
#define LED_STEPS           14u             /* 7 色 x (亮 + 灭) */

/* 摩尔斯码 SOS：S = ...  O = ---  S = ... */
#define SOS_DIT_MS          200u            /* 短音 */
#define SOS_DAH_MS          600u            /* 长音 */
#define SOS_SYM_GAP_MS      200u            /* 符号内间隔 */
#define SOS_CHAR_GAP_MS     600u            /* 字母间隔 */
#define SOS_CYCLE_GAP_MS    1200u           /* 两轮之间静音 */

#endif /* APP_CONFIG_H */
