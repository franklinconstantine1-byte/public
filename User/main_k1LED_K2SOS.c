/**
 * ============================================================
 * K1 控制 RGB 七色闪烁 / K2 控制 SOS 报警 —— 纯寄存器版（非阻塞双任务）
 * ============================================================
 *
 * 【功能】
 *   K1（按一次开，再按一次关）：板载 RGB 全彩 LED 依次显示
 *       红 → 绿 → 蓝 → 黄 → 青 → 紫 → 白，循环往复；
 *       每种颜色亮 400ms、灭 100ms，形成明显"闪烁"效果；停止时全灭。
 *   K2（按一次开，再按一次关）：有源蜂鸣器循环发送摩尔斯码 SOS
 *       S = ... （三短）  O = --- （三长）  S = ... （三短），
 *       短 200ms / 长 600ms / 符号间隔 200ms / 字母间隔 600ms /
 *       两轮之间静音 1200ms；停止时静音。
 *
 *   两个功能完全独立：可以同时开、单独关、反复开关，互不干扰；
 *   任意时刻按下任意按键都会在 20ms 内被响应（主循环不使用阻塞延时）。
 *
 * 【硬件连接】依据《野火_指南者原理图_2020-05-06》与野火官方例程
 *   1) 按键（原理图第 2 页 "按键"）
 *        K1 / KEY1 -> PA0 ：R7(1K) 接按键到 3V3，R4(4.7K) 下拉到 GND，
 *                           C6(104) 硬件滤波
 *        K2 / KEY2 -> PC13：R11(1K) 接按键到 3V3，R5(4.7K) 下拉到 GND，
 *                           C14(104) 硬件滤波
 *        => 未按下 = 低电平，按下 = 高电平（KEY_ON = 1）
 *        配置为浮空输入即可（外部 4.7K 下拉已保证确定的低电平）。
 *   2) RGB 全彩 LED（原理图第 2 页 "LED"，D3 / RGBLED_5MM，共阳极接 3V3）
 *        PB5 -- R26(470R) --> 红 R（LED_R / TIM3_CH2）
 *        PB0 -- R24(330R) --> 绿 G（LED_G / TIM3_CH3）
 *        PB1 -- R44(100R) --> 蓝 B（LED_B / TIM3_CH4）
 *        => IO 输出低电平点亮，输出高电平熄灭
 *        七色 = 三原色 + 两两组合 + 三色全亮
 *   3) 有源蜂鸣器（原理图第 3 页 "BEEP1"）
 *        PA8 -- R19(1K) --> Q4(NPN) 基极，Q4 集电极接蜂鸣器到 3V3，
 *        R27(2.7K) 基极下拉，发射极接 GND
 *        => PA8 输出高电平 = 三极管导通 = 蜂鸣器响
 *        => PA8 输出低电平 = 截止 = 静音（无需 PWM，通电即响）
 *
 * 【寄存器配置摘要】
 *   RCC->APB2ENR : bit2 IOPAEN / bit3 IOPBEN / bit4 IOPCEN 置 1 开三个端口时钟
 *   GPIOA->CRL[3:0]   = 0x4  PA0  浮空输入 (CNF=01, MODE=00)
 *   GPIOA->CRH[3:0]   = 0x3  PA8  推挽输出 50MHz (CNF=00, MODE=11)
 *   GPIOB->CRL        : PB0[3:0] / PB1[7:4] / PB5[23:20] 各写 0x3 推挽输出
 *   GPIOC->CRH[23:20] = 0x4  PC13 浮空输入
 *   GPIOB->BSRR/BRR   : 置高(灭) / 拉低(亮)，位操作原子、不会被打断
 *   GPIOA->BSRR/BRR   : 置高(响) / 拉低(静音)
 *   SysTick           : 1ms 自动重装，只轮询 COUNTFLAG、不进中断
 *
 * 【为什么用非阻塞状态机】
 *   若用 DELAY(ms) 阻塞延时，蜂鸣器响 600ms 期间 CPU 无法读按键，
 *   K1 会"按了没反应"。这里让 SysTick 每 1ms 置一次 COUNTFLAG，
 *   主循环累计出毫秒时基 g_ms；LED 与 SOS 各自保存"下次动作时间"，
 *   到点才动作，因此两个任务并行且按键随时可响应。
 *
 * 【前提】startup_stm32f10x_hd.s 调用 SystemInit() 把 HCLK 配成 72MHz，
 *         故 1ms = 72000 个 HCLK 周期；改系统时钟必须同步改 CYCLES_PER_MS。
 */
#include "stm32f10x.h"     /* 唯一头文件：只提供寄存器定义 */

#define CYCLES_PER_MS   72000u   /* 72MHz 下 1ms 的 HCLK 周期数 */
#define DEBOUNCE_MS    20u      /* 按键软件消抖时间 */
#define LED_ON_MS      400u     /* 每种颜色的点亮时间 */
#define LED_OFF_MS     100u     /* 颜色之间的熄灭时间（形成闪烁） */
#define LED_STEPS      14u      /* 7 色 × (亮 + 灭) */

/* ---------------- 引脚位定义 ---------------- */
#define LED_R_PIN   (1u << 5)   /* PB5  红 */
#define LED_G_PIN   (1u << 0)   /* PB0  绿 */
#define LED_B_PIN   (1u << 1)   /* PB1  蓝 */
#define LED_MASK    (LED_R_PIN | LED_G_PIN | LED_B_PIN)   /* 0x23 */

#define BEEP_PIN    (1u << 8)   /* PA8  蜂鸣器，高电平响 */
#define KEY1_PIN    (1u << 0)   /* PA0  K1，按下为高 */
#define KEY2_PIN    (1u << 13)  /* PC13 K2，按下为高 */

/* ---------------- 颜色 / 输出操作 ----------------
 * SET_COLOR(on_mask)：要点亮的位拉低，其余位拉高熄灭（共阳极）
 */
#define SET_COLOR(on_mask) do {                                  \
        GPIOB->BRR  = ((uint32_t)(on_mask) & LED_MASK);          \
        GPIOB->BSRR = ((~(uint32_t)(on_mask)) & LED_MASK);       \
    } while (0)
#define LED_ALL_OFF()   SET_COLOR(0u)
#define BEEP_ON()       (GPIOA->BSRR = BEEP_PIN)
#define BEEP_OFF()      (GPIOA->BRR  = BEEP_PIN)

/* ---------------- 时基 ---------------- */
static volatile uint32_t g_ms;   /* 自上电以来的毫秒数 */

/* 判断目标时刻 t 是否已到达（无符号回绕安全：49 天后也不会出错） */
static unsigned char Time_Reached(uint32_t t)
{
    return (uint32_t)(g_ms - t) < 0x80000000u;
}

/* SysTick 只读一次 CTRL：读操作本身会清 COUNTFLAG，故每次下溢累计 1ms */
static void Tick_Update(void)
{
    if ((SysTick->CTRL & (1u << 16)) != 0u)
    {
        g_ms++;
    }
}

/* ---------------- 七色组合表 ---------------- */
static const uint16_t COLOR_TABLE[7] =
{
    LED_R_PIN,                                     /* 红 */
    LED_G_PIN,                                     /* 绿 */
    LED_B_PIN,                                     /* 蓝 */
    LED_R_PIN | LED_G_PIN,                         /* 黄 = 红 + 绿 */
    LED_G_PIN | LED_B_PIN,                         /* 青 = 绿 + 蓝 */
    LED_R_PIN | LED_B_PIN,                         /* 紫 = 红 + 蓝 */
    LED_R_PIN | LED_G_PIN | LED_B_PIN              /* 白 = 红 + 绿 + 蓝 */
};

/* ---------------- LED 七色闪烁任务 ---------------- */
static unsigned char led_run;     /* 1 = 运行，0 = 停止 */
static unsigned char led_step;    /* 0..13：偶数显示颜色，奇数熄灭 */
static uint32_t      led_next;    /* 下一次动作的毫秒时刻 */

static void LED_Start(void)
{
    led_run  = 1u;
    led_step = 0u;
    led_next = g_ms;              /* 立即显示第一种颜色 */
}

static void LED_Stop(void)
{
    led_run  = 0u;
    led_step = 0u;
    LED_ALL_OFF();                /* 停止后必须全灭 */
}

static void LED_Task(void)
{
    if (led_run == 0u || !Time_Reached(led_next))
    {
        return;
    }

    if ((led_step & 1u) == 0u)
    {
        SET_COLOR(COLOR_TABLE[led_step >> 1]);   /* 亮：显示第 step/2 种颜色 */
        led_next = g_ms + LED_ON_MS;
    }
    else
    {
        LED_ALL_OFF();                           /* 灭：制造闪烁间隔 */
        led_next = g_ms + LED_OFF_MS;
    }

    led_step++;
    if (led_step >= LED_STEPS)
    {
        led_step = 0u;
    }
}

/* ---------------- SOS 蜂鸣器任务 ---------------- */
typedef struct
{
    unsigned char on;      /* 1 = 响，0 = 静音 */
    uint16_t      ms;      /* 该段持续时间 */
} SOS_SEG;

/* S = ...  O = ---  S = ... （末尾 1200ms 为两轮之间的停顿） */
static const SOS_SEG SOS_SEQ[] =
{
    {1, 200}, {0, 200}, {1, 200}, {0, 200}, {1, 200}, {0, 600},   /* S */
    {1, 600}, {0, 200}, {1, 600}, {0, 200}, {1, 600}, {0, 600},   /* O */
    {1, 200}, {0, 200}, {1, 200}, {0, 200}, {1, 200}, {0, 1200}   /* S + 轮间隔 */
};
#define SOS_SEG_COUNT  (sizeof(SOS_SEQ) / sizeof(SOS_SEQ[0]))

static unsigned char sos_run;     /* 1 = 运行，0 = 停止 */
static unsigned char sos_idx;     /* 当前段序号 */
static uint32_t      sos_next;    /* 下一次切段的毫秒时刻 */

static void SOS_Start(void)
{
    sos_run  = 1u;
    sos_idx  = 0u;
    sos_next = g_ms;              /* 立即开始第一声 */
}

static void SOS_Stop(void)
{
    sos_run = 0u;
    sos_idx = 0u;
    BEEP_OFF();                   /* 停止后必须静音 */
}

static void SOS_Task(void)
{
    if (sos_run == 0u || !Time_Reached(sos_next))
    {
        return;
    }

    if (SOS_SEQ[sos_idx].on != 0u)
    {
        BEEP_ON();
    }
    else
    {
        BEEP_OFF();
    }
    sos_next = g_ms + SOS_SEQ[sos_idx].ms;

    sos_idx++;
    if (sos_idx >= (unsigned char)SOS_SEG_COUNT)
    {
        sos_idx = 0u;             /* 循环播放 */
    }
}

/* ---------------- 按键：边沿检测 + 20ms 消抖 ---------------- */
typedef struct
{
    volatile uint32_t *idr;      /* 输入数据寄存器地址 */
    uint32_t           pin;      /* 引脚位 */
    unsigned char      stable;   /* 已确认的稳定电平 */
    unsigned char      cand;     /* 待确认电平 */
    uint32_t           changed;  /* cand 变化时刻 */
} KEY_STATE;

static KEY_STATE key1;
static KEY_STATE key2;

/* 返回 1 表示检测到一次"按下"动作（上升沿），松开/抖动返回 0 */
static unsigned char Key_Pressed(KEY_STATE *k)
{
    unsigned char cur = ((*(k->idr) & k->pin) != 0u) ? 1u : 0u;

    if (cur != k->cand)                      /* 电平变化：重新开始计时 */
    {
        k->cand    = cur;
        k->changed = g_ms;
    }
    else if ((uint32_t)(g_ms - k->changed) >= DEBOUNCE_MS &&
             cur != k->stable)              /* 稳定 20ms 且确实变了 */
    {
        k->stable = cur;
        if (cur != 0u)                       /* 只在按下沿触发一次 */
        {
            return 1u;
        }
    }
    return 0u;
}

/* ---------------- 硬件初始化 ---------------- */
static void Fw_Init(void)
{
    /* 1. 开 GPIOA / GPIOB / GPIOC 时钟（APB2ENR bit2/3/4） */
    RCC->APB2ENR |= (1u << 2) | (1u << 3) | (1u << 4);

    /* 2. PA0 浮空输入（K1）；PA8 推挽输出 50MHz（蜂鸣器） */
    GPIOA->CRL &= ~(0xFu << 0);
    GPIOA->CRL |=  (0x4u << 0);             /* CNF=01 浮空输入, MODE=00 */
    GPIOA->CRH &= ~(0xFu << 0);
    GPIOA->CRH |=  (0x3u << 0);             /* CNF=00 推挽, MODE=11 50MHz */

    /* 3. PB0 / PB1 / PB5 推挽输出 50MHz（RGB LED） */
    GPIOB->CRL &= ~((0xFu << 0) | (0xFu << 4) | (0xFu << 20));
    GPIOB->CRL |=  ((0x3u << 0) | (0x3u << 4) | (0x3u << 20));

    /* 4. PC13 浮空输入（K2）：Pin13 落在 CRH[23:20] */
    GPIOC->CRH &= ~(0xFu << 20);
    GPIOC->CRH |=  (0x4u << 20);

    /* 5. 初始状态：LED 全灭、蜂鸣器静音 */
    LED_ALL_OFF();
    BEEP_OFF();

    /* 6. SysTick：1ms 自动重装，CLKSOURCE=HCLK(72MHz)，不使能中断 */
    SysTick->CTRL = 0u;
    SysTick->LOAD = CYCLES_PER_MS - 1u;
    SysTick->VAL  = 0u;
    SysTick->CTRL = (1u << 2) | 1u;         /* bit2 时钟源 + bit0 使能 */

    /* 7. 按键状态初始化（默认低电平 = 未按下） */
    key1.idr = &GPIOA->IDR;  key1.pin = KEY1_PIN;
    key1.stable = 0u;  key1.cand = 0u;  key1.changed = 0u;
    key2.idr = &GPIOC->IDR;  key2.pin = KEY2_PIN;
    key2.stable = 0u;  key2.cand = 0u;  key2.changed = 0u;

    led_run = 0u;  sos_run = 0u;           /* 上电两个功能都停止 */
}

/* ---------------- 主循环的单次轮询 ---------------- */
static void Fw_Poll(void)
{
    Tick_Update();                          /* 累计 1ms 时基 */

    if (Key_Pressed(&key1))                 /* K1：切换七色闪烁 */
    {
        if (led_run != 0u) { LED_Stop();  }
        else              { LED_Start(); }
    }
    if (Key_Pressed(&key2))                 /* K2：切换 SOS 报警 */
    {
        if (sos_run != 0u) { SOS_Stop();  }
        else              { SOS_Start(); }
    }

    LED_Task();                             /* 两个任务各自按时间线推进 */
    SOS_Task();
}

int main(void)
{
    Fw_Init();

    for (;;)                                /* 嵌入式程序不允许从 main 返回 */
    {
        Fw_Poll();
    }
}
