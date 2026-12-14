/**
 * =========================================================================
 * main.c  工程化调度入口
 * =========================================================================
 *
 * 【分层】
 *   app_config.h        引脚、极性、EXTI / USART 映射、时序宏、模式开关
 *   bsp.c / bsp.h       唯一直接使用标准库函数的硬件抽象层
 *                       （含 SysTick、EXTI 与 USART1 中断向量）
 *   mod_key.c / .h      轮询按键 K1 / K2（功能文件 1）
 *   mod_led.c / .h      RGB 七色闪烁 + 手动静态色仲裁（功能文件 2）
 *   mod_sos.c / .h      SOS 报警（功能文件 3）
 *   mod_irq_ctrl.c/.h   外部中断按键：K1 控灯、K2 控蜂鸣器（功能文件 4）
 *   mod_uart_echo.c/.h  串口回响：收到什么原样发回（本次新增的功能文件 5）
 *   main.c              只做初始化 + 事件分发 + 轮询调度
 *
 * 【本次新增：串口回响 echo】
 *   USART1  PA9 = TX，PA10 = RX，115200-8-N-1，接板载 USB 转串口
 *   电脑串口助手发一个字节 -> 板子原样回发一个字节
 *   RXNE 中断只把字节放进环形缓冲，TXE 中断只负责把字节发出去；
 *   MOD_UartEcho_Task() 在主循环里做"取出 -> 放回"，全部非阻塞。
 *   串口引脚与 LED / 蜂鸣器 / 按键都不重叠，可与原有功能同时工作。
 *
 * 【原有：中断控灯 + 中断控蜂鸣器】APP_KEY_DRIVER = 1（见 app_config.h）
 *   K1 (PA0 / EXTI0)   按一次 -> 切到下一种颜色，7 色后第 8 次熄灭，循环
 *   K2 (PC13 / EXTI13) 按一次 -> 蜂鸣器开始 SOS 报警，再按一次 -> 停止静音
 *   两路事件独立、硬件不共用，灯与蜂鸣器可同时工作、互不干扰。
 *
 * 【模式互斥】同一组物理按键只能由一套驱动消费，否则一次按下会同时
 *   触发"轮询事件"和"中断事件"。改 APP_KEY_DRIVER 即可整体切换：
 *     0 = 轮询：K1 开/关七色闪烁，K2 开/关 SOS（原行为不变）
 *     1 = 中断：K1 控灯，K2 控蜂鸣器（默认）
 *
 * 【硬件】野火指南者，STM32F103HD，HCLK = 72MHz
 *   K1 -> PA0，K2 -> PC13（浮空输入 + 外部下拉，按下为高）
 *   RGB 共阳极：PB5 红 / PB0 绿 / PB1 蓝（低电平点亮）
 *   有源蜂鸣器：PA8（高电平响）
 *   串口：USART1 PA9 / PA10（板载 CH340 USB 转串口）
 *
 * 【Keil 工程】USER 组需包含 bsp.c、mod_key.c、mod_led.c、mod_sos.c、
 *   mod_irq_ctrl.c、mod_uart_echo.c；FWLB 组需包含 stm32f10x_exti.c 与
 *   stm32f10x_usart.c。编译宏 STM32F10X_HD + USE_STDPERIPH_DRIVER，
 *   include 路径含 User。若 USER 组里还加入了 stm32f10x_it.c，请把其中
 *   空的同名中断函数删掉或把该文件移出工程，否则与 bsp.c 的定义重复。
 * ========================================================================= */

#include "bsp.h"
#include "mod_key.h"
#include "mod_led.h"
#include "mod_sos.h"
#include "mod_irq_ctrl.h"
#include "mod_uart_echo.h"

int main(void)
{
    /* 初始化顺序：硬件层 -> 各模块 */
    BSP_Init();
    MOD_LED_Init();
    MOD_SOS_Init();
    MOD_UartEcho_Init();     /* 串口：初始化 USART1 并发出上电提示 */

#if (APP_KEY_DRIVER == 1u)
    MOD_IrqCtrl_Init();      /* 中断按键：配置 AFIO / EXTI / NVIC，复位两路输出 */
#else
    MOD_Key_Init();          /* 轮询按键：仅初始化状态，不占用中断 */
#endif

    for (;;)                 /* 嵌入式程序不允许从 main 返回 */
    {
#if (APP_KEY_DRIVER == 1u)
        /* 事件由 EXTI 投递，Task 里消抖与分发，全部非阻塞 */
        MOD_IrqCtrl_Task();  /* K1 -> 灯，K2 -> 蜂鸣器 */
        MOD_LED_Task();      /* 静态色时立即返回；闪烁模式则按状态机接管 */
        MOD_SOS_Task();      /* K2 启动后驱动 SOS 节奏；未启动立即返回 */
        MOD_UartEcho_Task(); /* 串口回响：每轮最多处理 8 个字节 */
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
        MOD_UartEcho_Task(); /* 串口回响在两种按键模式下都工作 */
#endif
    }
}
