/**
 * =========================================================================
 * main.c  工程化调度入口（在原 main.c 上改动，文件本身保留）
 * =========================================================================
 *
 * 【这一版做了什么】
 *   把原来 311 行的 main_k1LED_K2SOS_lib.c 按工程化思维拆开：
 *     app_config.h        引脚、极性、时序宏（换板子只改这里）
 *     bsp.c / bsp.h       唯一直接使用标准库函数的硬件抽象层
 *     mod_key.c / .h      K1 / K2 消抖与事件（功能文件 1）
 *     mod_led.c / .h      RGB 七色闪烁（功能文件 2）
 *     mod_sos.c / .h      SOS 报警（功能文件 3）
 *     main.c              只做事件分发 + 轮询调度
 *   功能、引脚、时序与原版完全一致，行为不变，只是结构变了。
 *
 * 【功能】
 *   K1 按一次开 / 再按一次关：RGB 七色闪烁（每色亮 400ms 灭 100ms）
 *   K2 按一次开 / 再按一次关：有源蜂鸣器循环发送摩尔斯码 SOS
 *   两个模块各自独立状态机，可同时运行，互不干扰；按键 20ms 消抖。
 *
 * 【硬件】野火指南者，STM32F103HD，HCLK = 72MHz
 *   K1 -> PA0，K2 -> PC13（浮空输入 + 外部下拉，按下为高）
 *   RGB 共阳极：PB5 红 / PB0 绿 / PB1 蓝（低电平点亮）
 *   有源蜂鸣器：PA8（高电平发声）
 *
 * 【Keil 工程需要做的两件事】
 *   1. 把 bsp.c、mod_key.c、mod_led.c、mod_sos.c 加入 USER 组一起编译；
 *      include 路径需包含 User 目录（原来的 CMSIS / FWlib/inc 保持不变）。
 *   2. 编译需定义 STM32F10X_HD 与 USE_STDPERIPH_DRIVER。
 *      若 USER 组里还加入了 stm32f10x_it.c，请把其中空的 SysTick_Handler
 *      删掉或把该文件移出工程，否则与 bsp.c 的定义重复。
 *
 * 【原文件备份】改动前的内容已另存为 main_RGB_diag_original.c，
 *   且工程有 .git，随时可以回溯。
 * ========================================================================= */

#include "bsp.h"
#include "mod_key.h"
#include "mod_led.h"
#include "mod_sos.h"

int main(void)
{
    KeyEvt_t evt;

    /* 初始化顺序：硬件层 -> 各模块 */
    BSP_Init();
    MOD_Key_Init();
    MOD_LED_Init();
    MOD_SOS_Init();

    for (;;)                             /* 嵌入式程序不允许从 main 返回 */
    {
        /* 1. 事件分发：按键只改"谁在运行"，不直接操作硬件 */
        evt = MOD_Key_Scan();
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

        /* 2. 统一调度：每个 Task 都非阻塞，跑完立刻让出 CPU
         *    以后新增功能 = 新增一对 .c/.h，在这里加一行 XXX_Task() */
        MOD_LED_Task();
        MOD_SOS_Task();
    }
}
