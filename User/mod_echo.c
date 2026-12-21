#include "mod_echo.h"
#include "bsp_uart.h"
#include "app_config.h"
#include "mod_clock.h"
#if APP_MQTT
#include "mqtt_setup.h"
#endif

/* =========================================================================
 * mod_echo.c  串口回显业务层
 *
 * 常规字节原样回显并识别校时。MQTT 版单独处理 STX 开始的配网帧，不回显密码。
 * 硬件的初始化、中断、收发缓冲都在 bsp_uart.c，本模块不碰寄存器。
 *
 * 非阻塞约定（与其它 Task 一致）：
 *   - 每轮主循环最多回显 UART1_MAX_PER_TASK 个字节，处理完立即返回；
 *   - 不等待、不独占 CPU，保证按键中断与 LED / 蜂鸣器调度不被拖慢。
 * ========================================================================= */

void MOD_Echo_Init(void)
{
    BSP_Uart1_Init();
}

void MOD_Echo_Task(void)
{
    uint8_t byte;
    uint16_t n = 0u;

    while (n < (uint16_t)UART1_MAX_PER_TASK &&
           BSP_Uart1_TryRead(&byte) != 0u)
    {
#if APP_MQTT
        if(Setup_Byte(byte)) { ++n; continue; }
#endif
        BSP_Uart1_Write(byte);      /* 原样放回发送队列 */
        MOD_Clock_Rx(byte);        /* 保留回显，旁路识别 @HH:MM:SS */
        n++;
    }
}
