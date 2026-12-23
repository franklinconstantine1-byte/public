/**
 * =========================================================================
 * main.c  工程化调度入口（FreeRTOS 版）
 * =========================================================================
 *
 * 【分层】
 *   app_config.h        引脚、极性、EXTI 映射、时序宏、模式开关
 *   bsp.c / bsp.h       唯一直接使用标准库函数的硬件抽象层
 *                       （GPIO / EXTI / NVIC；SysTick 已交 FreeRTOS）
 *   mod_key.c / .h      轮询按键 K1 / K2（功能文件 1）
 *   mod_led.c / .h      RGB 七色闪烁 + 手动静态色仲裁（功能文件 2）
 *   mod_sos.c / .h      SOS 报警（功能文件 3）
 *   mod_irq_ctrl.c/.h   外部中断按键：K1 控灯、K2 控蜂鸣器（功能文件 4）
 *   bsp_uart.c / .h     USART1 串口硬件层（含 USART1_IRQHandler）
 *   ringbuf.c / .h      通用环形字节队列（串口收发共用）
 *   mod_echo.c / .h     串口回显业务（功能文件 5）
 *   bsp_dht11.c / .h    DHT11 单总线硬件层（PE6，含微秒时序）
 *   mod_dht11.c / .h    DHT11 温湿度采集 + 串口上行业务（功能文件 6）
 *   mod_steps.c         MPU-6050 采样与计步，独立于当前页面
 *   mod_display.c       LCD 单一写入任务，按需刷新三页
 *   main.c              创建各模块任务 + 启动 FreeRTOS 调度器
 *
 * 【任务划分】每个功能模块 = 一个 FreeRTOS 任务，优先级数值越大越优先：
 *   taskKey    优先级 3   按键消抖 + 分发（最需及时响应）
 *   taskLed    优先级 2   RGB 七色闪烁
 *   taskSos    优先级 2   蜂鸣器 SOS
 *   taskDHT11  优先级 2   PE6 下降沿计时、温湿度解码与上报
 *   taskSteps  优先级 2   JP5 软件 I2C，每 20ms 采集三轴加速度
 *   taskLCD    优先级 1   JP8 横屏，点翻页按钮或长按 K1 翻页
 *   taskEcho   优先级 1   串口回显（最低，靠中断队列驱动）
 *
 * DHT11 任务按采样间隔唤醒，采集时由 EXTI6 中断记录时间戳。
 * 按键、灯、蜂鸣器、回显任务每 10ms 执行一轮状态机。
 *
 * 【中断与 RTOS】EXTI 按键中断、USART1 收发中断都只做"置事件位 / 读写
 *   ringbuf"这类裸机操作，不调用任何 RTOS API，因此无需 FromISR 封装。
 *   SysTick 已由 FreeRTOS 接管（见 FreeRTOSConfig.h 的中断向量映射）。
 *
 * 【硬件】野火指南者，STM32F103HD，HCLK = 72MHz
 *   K1 -> PA0，K2 -> PC13（浮空输入 + 外部下拉，按下为高）
 *   RGB 共阳极：PB5 红 / PB0 绿 / PB1 蓝（低电平点亮）
 *   有源蜂鸣器：PA8（高电平响）
 *   DHT11 -> PE6（单总线，数据线）
 *   MPU-6050 -> PB6/SCL、PB7/SDA，3V3 供电，共地，INT 不接
 *
 * 【Keil 工程】USER 组：bsp.c、mod_key.c、mod_led.c、mod_sos.c、
 *   mod_irq_ctrl.c、bsp_uart.c、ringbuf.c、mod_echo.c、bsp_dht11.c、
 *   mod_dht11.c；FWLB 组：stm32f10x_exti.c、stm32f10x_usart.c；
 *   新增 FreeRTOS 组：tasks.c、queue.c、list.c、timers.c、event_groups.c、
 *   stream_buffer.c、port.c、heap_4.c。
 *   编译宏 STM32F10X_HD + USE_STDPERIPH_DRIVER，include 路径含 User 与
 *   Libraries/FreeRTOS/include。
 *   若 USER 组还含 stm32f10x_it.c，请删除其 SysTick/PendSV/SVC 空函数
 *   或把该文件移出工程，否则与 FreeRTOS / bsp.c 重复定义。
 * ========================================================================= */

#include "bsp.h"
#include "mod_key.h"
#include "mod_led.h"
#include "mod_sos.h"
#include "mod_irq_ctrl.h"
#include "mod_echo.h"
#include "mod_dht11.h"
#include "mod_display.h"
#include "mod_steps.h"
#if APP_MQTT
#include "mod_mqtt.h"
#if (APP_KEY_DRIVER != 1u)
#error MQTT requires the EXTI key driver
#endif
#endif

#include "FreeRTOS.h"
#include "task.h"

/* ---------------- 任务参数 ----------------
 * 栈深单位是"字"(4字节)，DHT11 任务有 char line[48] 局部缓冲，
 * 给足 256 字 = 1KB。LCD 任务 384 字，分块像素缓冲在静态区。 */
#define TASK_KEY_STACK      128u
#define TASK_LED_STACK      128u
#define TASK_SOS_STACK      128u
#define TASK_DHT11_STACK    256u
#define TASK_ECHO_STACK     128u
#define TASK_LCD_STACK      384u
#define TASK_STEPS_STACK    192u

#define TASK_KEY_PRIO       3u
#define TASK_LED_PRIO       2u
#define TASK_SOS_PRIO       2u
#define TASK_DHT11_PRIO     2u
#define TASK_ECHO_PRIO      1u
#define TASK_LCD_PRIO       1u
#define TASK_STEPS_PRIO     2u

/* 任务体每轮调完 Task() 后让出的时间（ms），保证 CPU 不被独占 */
#define TASK_YIELD_MS       10u

static void vTaskLed(void *pv)
{
    (void)pv;
    for (;;)
    {
        MOD_LED_Task();
        vTaskDelay(pdMS_TO_TICKS(TASK_YIELD_MS));
    }
}

static void vTaskSos(void *pv)
{
    (void)pv;
    for (;;)
    {
#if APP_MQTT
        taskENTER_CRITICAL();
#endif
        MOD_SOS_Task();
#if APP_MQTT
        taskEXIT_CRITICAL();
#endif
        vTaskDelay(pdMS_TO_TICKS(TASK_YIELD_MS));
    }
}

static void vTaskKey(void *pv)
{
    (void)pv;
    for (;;)
    {
#if (APP_KEY_DRIVER == 1u)
        MOD_IrqCtrl_Task();     /* 中断按键：消抖 + 分发（K1 控灯 / K2 控蜂鸣器） */
#else
        {
            KeyEvt_t evt = MOD_Key_Scan();  /* 轮询按键 */
            if ((evt & KEY_EVT_K1) != 0u)
            {
                if (MOD_LED_IsRunning() != 0u) { MOD_LED_Stop();  }
                else                          { MOD_LED_Start(); }
            }
            if ((evt & KEY_EVT_K2) != 0u)
            {
                if (MOD_SOS_IsRunning() != 0u) { MOD_SOS_Stop();  }
                else                          { MOD_SOS_Start(); }
            }
        }
#endif
        vTaskDelay(pdMS_TO_TICKS(TASK_YIELD_MS));
    }
}

static void vTaskDHT11(void *pv)
{
    (void)pv;
    MOD_DHT11_Init();
    vTaskDelay(pdMS_TO_TICKS(DHT11_FIRST_DELAY_MS));
    for (;;)
    {
        MOD_DHT11_Task();
        vTaskDelay(pdMS_TO_TICKS(DHT11_SAMPLE_MS));
    }
}

static void vTaskEcho(void *pv)
{
    (void)pv;
    for (;;)
    {
        MOD_Echo_Task();        /* 串口回显，消费中断入队的 ringbuf */
        vTaskDelay(pdMS_TO_TICKS(TASK_YIELD_MS));
    }
}

/* ---------------- 栈溢出钩子（configCHECK_FOR_STACK_OVERFLOW=2 需要） -------- */
void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName)
{
    (void)xTask;
    (void)pcTaskName;
    /* 栈溢出：死循环停在此处，便于调试器定位是哪个任务栈不够 */
    taskDISABLE_INTERRUPTS();
    for (;;)
    {
    }
}

/* ---------------- 主函数：初始化 + 创建任务 + 启动调度器 ---------------- */
int main(void)
{
    /* 硬件层 + 各模块初始化（顺序：硬件层 -> 各模块） */
    BSP_Init();
    MOD_LED_Init();
    MOD_SOS_Init();
    MOD_Echo_Init();         /* 串口：初始化 USART1 与收发队列 */

#if (APP_KEY_DRIVER == 1u)
    MOD_IrqCtrl_Init();      /* 中断按键：AFIO / EXTI / NVIC */
#else
    MOD_Key_Init();          /* 轮询按键：仅初始化状态 */
#endif

    /* 创建各模块任务（优先级数值越大越优先） */
    if (xTaskCreate(vTaskKey,   "key",   TASK_KEY_STACK,   NULL, TASK_KEY_PRIO,   NULL) != pdPASS) { for (;;) {} }
    if (xTaskCreate(vTaskLed,   "led",   TASK_LED_STACK,   NULL, TASK_LED_PRIO,   NULL) != pdPASS) { for (;;) {} }
    if (xTaskCreate(vTaskSos,   "sos",   TASK_SOS_STACK,   NULL, TASK_SOS_PRIO,   NULL) != pdPASS) { for (;;) {} }
    if (xTaskCreate(vTaskDHT11, "dht11", TASK_DHT11_STACK, NULL, TASK_DHT11_PRIO, NULL) != pdPASS) { for (;;) {} }
    if (xTaskCreate(vTaskEcho,  "echo",  TASK_ECHO_STACK,  NULL, TASK_ECHO_PRIO,  NULL) != pdPASS) { for (;;) {} }

    if (xTaskCreate(MOD_Steps_Task, "steps", TASK_STEPS_STACK, NULL, TASK_STEPS_PRIO, NULL) != pdPASS) { for (;;) {} }
    if (xTaskCreate(MOD_Display_Task, "lcd", TASK_LCD_STACK, NULL, TASK_LCD_PRIO, NULL) != pdPASS) { for (;;) {} }

    /* 启动调度器：从此进入 FreeRTOS 管理，永不返回 */
#if APP_MQTT
    /* 512 words for ESP-AT and packet handling, independent of LCD and DHT11. */
    if (xTaskCreate(MOD_Mqtt_Task, "mqtt", 2304u, NULL, 1u, NULL) != pdPASS) { for (;;) {} }
#endif
    vTaskStartScheduler();

    /* 调度器启动失败才会走到这里（通常是堆内存不足） */
    for (;;)
    {
    }
}
