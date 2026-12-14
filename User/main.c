/**
 * =========================================================================
 * main.c  工程化调度入口
 * =========================================================================
 *
 * 【分层】
 *   app_config.h        引脚、极性、EXTI 映射、时序宏、模式开关（换板子只改这里）
 *   bsp.c / bsp.h       唯一直接使用标准库函数的硬件抽象层（含 SysTick 与 EXTI 向量）
 *   mod_key.c / .h      轮询按键 K1 / K2（功能文件 1）
 *   mod_led.c / .h      RGB 七色闪烁 + 手动静态色仲裁（功能文件 2）
 *   mod_sos.c / .h      SOS 报警（功能文件 3）
 *   mod_key_irq.c / .h  外部中断按键控灯（本次新增的功能文件 4）
 *   main.c              只做初始化 + 事件分发 + 轮询调度
 *
 * 【本次新增：中断按键控灯】APP_KEY_DRIVER = 1（见 app_config.h）
 *   K1 (PA0 / EXTI0)   按一次 -> 切换到下一种颜色，7 色循环
 *   K2 (PC13 / EXTI13) 按一次 -> 熄灭 LED
 *   中断服务程序在 bsp.c，只清标志 + 置事件位；
 *   20ms 消抖、决策在 MOD_KeyIrq_Task()，LED 输出交给 mod_led 仲裁。
 *
 * 【模式互斥】同一组物理按键只能由一套驱动消费，否则一次按下会同时
 *   触发"轮询事件"和"中断事件"。改 APP_KEY_DRIVER 即可整体切换：
 *     0 = 轮询：K1 开/关七色闪烁，K2 开/关 SOS（原行为不变）
 *     1 = 中断：K1 切色，K2 关灯（本次新增，默认）
 *
 * 【硬件】野火指南者，STM32F103HD，HCLK = 72MHz
 *   K1 -> PA0，K2 -> PC13（浮空输入 + 外部下拉，按下为高）
 *   RGB 共阳极：PB5 红 / PB0 绿 / PB1 蓝（低电平点亮）
 *   有源蜂鸣器：PA8（高电平响）
 *
 * 【Keil 工程】USER 组需包含 bsp.c、mod_key.c、mod_led.c、mod_sos.c、
 *   mod_key_irq.c；FWLB 组需包含 stm32f10x_exti.c（EXTI_Init 等）。
 *   编译宏 STM32F10X_HD + USE_STDPERIPH_DRIVER，include 路径含 User。
 *   若 USER 组里还加入了 stm32f10x_it.c，请把其中空的 SysTick_Handler
 *   删掉或把该文件移出工程，否则与 bsp.c 的定义重复。
 * ========================================================================= */

#include "bsp.h"
#include "mod_key.h"
#include "mod_led.h"
#include "mod_sos.h"
#include "mod_key_irq.h"

int main(void)
{
    /* 初始化顺序：硬件层 -> 各模块 */
    BSP_Init();
    MOD_LED_Init();
    MOD_SOS_Init();

#if (APP_KEY_DRIVER == 1u)
    MOD_KeyIrq_Init();       /* 中断按键控灯：配置 AFIO / EXTI / NVIC */
#else
    MOD_Key_Init();          /* 轮询按键：仅初始化状态，不占用中断 */
#endif

    for (;;)                 /* 嵌入式程序不允许从 main 返回 */
    {
#if (APP_KEY_DRIVER == 1u)
        /* 事件由 EXTI 投递，Task 里消抖与分发，全部非阻塞 */
        MOD_KeyIrq_Task();
        MOD_LED_Task();      /* 静态色模式立即返回；闪烁模式则接管 LED */
        MOD_SOS_Task();      /* 未启动立即返回，保留调度位便于以后扩展 */
#else
        KeyEvt_t evt;        /* C90：变量声明在块首 */

        /* 事件分发：按键只改"谁在运行"，不直接操作硬件 */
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

        /* 统一调度：每个 Task 都非阻塞，跑完立刻让出 CPU
         * 以后新增功能 = 新增一对 .c/.h，在这里加一行 XXX_Task() */
        MOD_LED_Task();
        MOD_SOS_Task();
#endif
    }
}
