#include "buzzer.h"
#include "delay.h"

// 蜂鸣器初始化：推挽输出，默认低电平（不响）
void Buzzer_Init(void)
{
    GPIO_InitTypeDef GPIO_InitStructure;

    // 1. 开启 GPIOB 时钟（APB2 总线）
    RCC_APB2PeriphClockCmd(BUZZER_RCC, ENABLE);

    // 2. 配置结构体参数
    GPIO_InitStructure.GPIO_Pin   = BUZZER_PIN;      // 管脚编号
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz; // 工作速度
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_Out_PP; // 推挽输出

    // 3. 调用初始化函数
    GPIO_Init(BUZZER_PORT, &GPIO_InitStructure);

    // 4. 默认关闭蜂鸣器
    Buzzer_Off();
}

// 蜂鸣器响（有效电平由 BUZZER_ACTIVE_LEVEL 决定）
void Buzzer_On(void)
{
#if (BUZZER_ACTIVE_LEVEL != 0)
    GPIO_SetBits(BUZZER_PORT, BUZZER_PIN);
#else
    GPIO_ResetBits(BUZZER_PORT, BUZZER_PIN);
#endif
}

// 蜂鸣器停（输出与有效电平相反）
void Buzzer_Off(void)
{
#if (BUZZER_ACTIVE_LEVEL != 0)
    GPIO_ResetBits(BUZZER_PORT, BUZZER_PIN);
#else
    GPIO_SetBits(BUZZER_PORT, BUZZER_PIN);
#endif
}

// 响 times 次：响 ms 毫秒 + 停 ms 毫秒
void Buzzer_Beep(uint8_t times, uint16_t ms)
{
    uint8_t i;
    for (i = 0; i < times; i++)
    {
        Buzzer_On();
        Delay_Ms(ms);
        Buzzer_Off();
        Delay_Ms(ms);
    }
}
