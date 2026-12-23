/*
 * FreeRTOS Kernel V11.3.3
 * FreeRTOSConfig.h - 野火指南者 STM32F103VET6 (Cortex-M3) 工程配置
 *
 * 适配要点：
 *   - 编译器 ARMCC V5（Keil MDK），移植层 portable/RVDS/ARM_CM3
 *   - 时钟 72MHz（SystemInit 已配好，HSE 8MHz -> PLL x9）
 *   - NVIC_PriorityGroup_4（全部 4 位用于抢占，见 app_config.h）
 *   - DHT11 的 EXTI6 优先级为 2，只记录时间戳，不调用任何内核 API
 *   - SysTick / PendSV 用最低优先级，由 FreeRTOS 接管
 */

#ifndef FREERTOS_CONFIG_H
#define FREERTOS_CONFIG_H

/* 让编译器在编译 FreeRTOS 内核前先包含本工程已有的系统头（提供 uint32_t 等） */
#include <stdint.h>

/* 中断向量的名字映射：启动文件 startup_stm32f10x_hd.s 里的向量表用的是
 * 标准名 SVC_Handler / PendSV_Handler / SysTick_Handler，而 V11 移植层里的
 * 实现函数名是 vPortSVCHandler / xPortPendSVHandler / xPortSysTickHandler。
 * 这里把三者接上，让向量表正确跳转到 FreeRTOS 的实现。 */
#define vPortSVCHandler       SVC_Handler
#define xPortPendSVHandler    PendSV_Handler
#define xPortSysTickHandler   SysTick_Handler

/* ---------------- 硬件描述 ---------------- */
#define configCPU_CLOCK_HZ               ( 72000000UL )  /* HCLK = 72MHz */
#define configTICK_RATE_HZ               ( 1000 )        /* 1ms 心跳，与原 SysTick 时基一致 */

/* ---------------- 调度行为 ---------------- */
#define configUSE_PREEMPTION             1              /* 抢占式调度 */
#define configUSE_TIME_SLICING           1              /* 同优先级任务时间片轮转 */
#define configUSE_PORT_OPTIMISED_TASK_SELECTION  1       /* 用 CLZ 指令优化选任务（Cortex-M3 支持） */
#define configUSE_TICKLESS_IDLE          0              /* 不启用低功耗 tickless */
#define configMAX_PRIORITIES             6              /* 优先级 0..5，够本工程 4 个任务 */
#define configMINIMAL_STACK_SIZE         ( 128 )        /* 空闲任务栈（字） */
#define configMAX_TASK_NAME_LEN          16             /* 任务名字符数（含结尾） */
#define configTICK_TYPE_WIDTH_IN_BITS    TICK_TYPE_WIDTH_32_BITS  /* 32 位 tick 计数 */
#define configIDLE_SHOULD_YIELD          1
#define configUSE_MINI_LIST_ITEM         1
#define configSTACK_DEPTH_TYPE           size_t

/* Group_4：优先级数值 0..4 不得调用内核 API，5..15 可调用 FromISR。
 * 写 BASEPRI 时使用左移 4 位后的寄存器值。 */
#define configPRIO_BITS                   4                 /* Cortex-M3 用高 4 位表达优先级 */
#define configLIBRARY_LOWEST_INTERRUPT_PRIORITY        15
#define configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY   5
#define configKERNEL_INTERRUPT_PRIORITY       ( configLIBRARY_LOWEST_INTERRUPT_PRIORITY << ( 8 - configPRIO_BITS ) )
#define configMAX_SYSCALL_INTERRUPT_PRIORITY  ( configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY << ( 8 - configPRIO_BITS ) )

/* ---------------- 内存分配 ---------------- */
#define configSUPPORT_STATIC_ALLOCATION   0              /* 本工程只用动态分配（xTaskCreate） */
#define configSUPPORT_DYNAMIC_ALLOCATION  1
#define configTOTAL_HEAP_SIZE             ( 18 * 1024 )   /* 18KB 堆，64KB RAM 够用 */
#define configAPPLICATION_ALLOCATED_HEAP  0
#define configHEAP_CLEAR_MEMORY_ON_FREE   1

/* ---------------- 软件定时器（本工程暂未用，但 timers.c 已加入，保留配置） ---- */
#define configUSE_TIMERS                  0              /* 暂不用软件定时器 */
#define configTIMER_TASK_PRIORITY         ( configMAX_PRIORITIES - 1 )
#define configTIMER_TASK_STACK_DEPTH      configMINIMAL_STACK_SIZE
#define configTIMER_QUEUE_LENGTH          10

/* ---------------- 事件组 / 流缓冲（event_groups.c / stream_buffer.c 已加入） ---- */
#define configUSE_EVENT_GROUPS            0              /* 暂不用，减小编译体积 */
#define configUSE_STREAM_BUFFERS          0

/* 中断 handler 安装方式：本工程用"直接路由"（#define vPortSVCHandler -> SVC_Handler），
 * 保持默认 1，内核会在启动时校验 SVC/PendSV 向量是否正确安装。 */
#define configCHECK_HANDLER_INSTALLATION  1

/* ---------------- 功能开关 ---------------- */
#define configUSE_TASK_NOTIFICATIONS      1
#define configUSE_MUTEXES                 1
#define configUSE_RECURSIVE_MUTEXES       1
#define configUSE_COUNTING_SEMAPHORES     1
#define configUSE_QUEUE_SETS              0
#define configUSE_APPLICATION_TASK_TAG    0
#define configUSE_POSIX_ERRNO             0
#define configUSE_CO_ROUTINES             0
#define configMAX_CO_ROUTINE_PRIORITIES   1

/* ---------------- Hook / 回调 ---------------- */
#define configUSE_IDLE_HOOK               0
#define configUSE_TICK_HOOK               0
#define configUSE_MALLOC_FAILED_HOOK      0
#define configUSE_DAEMON_TASK_STARTUP_HOOK 0
#define configCHECK_FOR_STACK_OVERFLOW    2              /* 检测栈溢出（模式2，需提供钩子） */

/* ---------------- 调试辅助 ---------------- */
#define configGENERATE_RUN_TIME_STATS     0
#define configUSE_TRACE_FACILITY          0
#define configUSE_STATS_FORMATTING_FUNCTIONS 0

/* configASSERT：断言失败时死循环，便于调试器定位 */
#define configASSERT( x )                 if( ( x ) == 0 ) { taskDISABLE_INTERRUPTS(); for( ; ; ); }

/* 栈溢出钩子 vApplicationStackOverflowHook 的声明由 task.h 自动提供，
 * 实现放在 main.c（configCHECK_FOR_STACK_OVERFLOW=2 时需提供）。 */

/* ---------------- 内核 API 包含开关 ---------------- */
#define INCLUDE_vTaskPrioritySet          1
#define INCLUDE_uxTaskPriorityGet         1
#define INCLUDE_vTaskDelete               1
#define INCLUDE_vTaskSuspend              1
#define INCLUDE_xTaskDelayUntil           1
#define INCLUDE_vTaskDelay                1
#define INCLUDE_xTaskGetSchedulerState    1
#define INCLUDE_xTaskGetCurrentTaskHandle 1
#define INCLUDE_uxTaskGetStackHighWaterMark 1
#define INCLUDE_xTaskGetIdleTaskHandle    0
#define INCLUDE_eTaskGetState             0
#define INCLUDE_xTimerPendFunctionCall    0
#define INCLUDE_xTaskAbortDelay           0
#define INCLUDE_xTaskGetHandle            0
#define INCLUDE_xTaskResumeFromISR        1

/* ---------------- 兼容性 ---------------- */
#define configENABLE_BACKWARD_COMPATIBILITY 0

#endif /* FREERTOS_CONFIG_H */
