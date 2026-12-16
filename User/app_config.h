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

/* ---------------- 串口回显（mod_echo / bsp_uart 模块） ----------------
 * USART1，PA9 = TX，PA10 = RX，115200 / 8N1 / 无流控。
 * 收、发各一个环形队列，容量见 ringbuf.h 的 RINGBUF_CAPACITY。
 * 换板子 / 换参数只改这里。 */
#define UART1_BAUDRATE      115200u
#define UART1_GPIO_PORT     GPIOA
#define UART1_TX_PIN        GPIO_Pin_9      /* PA9  = USART1_TX */
#define UART1_RX_PIN        GPIO_Pin_10     /* PA10 = USART1_RX */
#define UART1_GPIO_RCC      RCC_APB2Periph_GPIOA

/* USART1 中断优先级：与按键中断同抢占、不同子，互不打断、各自排队 */
#define UART1_NVIC_PREEMPTION  1u
#define UART1_NVIC_SUB         2u

/* 每轮主循环最多回显几个字节，避免独占 CPU */
#define UART1_MAX_PER_TASK  8u

/* =========================================================================
 * 中断优先级总表（NVIC_PriorityGroup_2：抢占 2 位 / 子 2 位，各 0..3）
 *   ---------------------------------------------------------------------
 *   中断              抢占  子   说明
 *   ---------------------------------------------------------------------
 *   EXTI0 / EXTI15_10  1     1   按键（K1 控灯 / K2 控蜂鸣器）
 *   USART1             1     2   串口回显
 *   SysTick            3     3   1ms 时基，最低，不打断任何业务
 *   ---------------------------------------------------------------------
 *   规则：抢占级能打断别人，子级只能排队不能打断；同抢占不同子即"互不干扰"。
 *   优先级分组由 bsp.c 的 BSP_Init() 统一调用 NVIC_PriorityGroupConfig 设置。
 * ========================================================================= */

/* ---------------- DHT11 温湿度传感器（bsp_dht11 / mod_dht11 模块） ----------------
 * 野火指南者原理图 U16 专用接口：1 VDD=3V3 / 2 DATA=PE6 / 3 NC / 4 GND。
 * 单总线开漏式通信，数据线接 PE6；模块板若未集成上拉，需在 DATA 与 VDD
 * 之间外接 4.7kΩ 上拉电阻。换引脚只改下面三个宏。 */
#define DHT11_PORT          GPIOE
#define DHT11_PIN           GPIO_Pin_6            /* PE6 = DHT11 DATA */
#define DHT11_GPIO_RCC      RCC_APB2Periph_GPIOE  /* GPIOE 挂在 APB2 */

/* 单总线时序（单位 µs，取自 DHT11 说明书表 7 典型值）。
 * 72MHz 下软件空转延时误差 <1µs，用典型值即可。 */
#define DHT11_START_LOW_US   20000u   /* 主机起始信号拉低（18~30ms） */
#define DHT11_HOLD_US        40u      /* 拉低后等待传感器响应 */
#define DHT11_ACK_WAIT_US    100u     /* 等待响应低电平窗口 */
#define DHT11_SAMPLE_US      35u      /* 读位采样点：落在"0"的26us与"1"的70us之间，偏前更稳 */
#define DHT11_BIT_WAIT_US    80u      /* 每位低电平 50~58us 后的等待上限 */

/* 采样周期与输出节奏 */
#define DHT11_SAMPLE_MS      2000u    /* 两次采样最小间隔 2s（说明书硬性要求） */

#endif /* APP_CONFIG_H */
