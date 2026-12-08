# 蜂鸣器上电响三声 - STM32F103（野火指南者）

## 功能
上电后蜂鸣器响 3 声（响 200ms + 停 200ms），之后停止。

## 硬件连接（依据野火指南者原理图 2020-05-06）
- 蜂鸣器控制脚：**PA8**
- 驱动电路：PA8 → R19(1K) → Q4(S8050, NPN) → 蜂鸣器 BEEP1 → 3V3
- 触发电平：**高电平响**（PA8 输出高时 NPN 导通）
- 蜂鸣器类型：**有源蜂鸣器**（符号带 P/G 极性标记，通电即响，无需 PWM）
- D6(IN4148) 为续流二极管，保护三极管

## 文件结构
```
main.c       主函数：初始化 + 响三声
buzzer.h     蜂鸣器驱动头文件（管脚、有效电平配置）
buzzer.c     蜂鸣器驱动（GPIO 推挽输出）
delay.h      延时模块头文件
delay.c      延时模块（SysTick，支持任意时长）
```

## 关键知识点（对应课程）
1. **GPIO 推挽输出**：GPIO_Mode_Out_PP，可输出高/低电平
2. **配置流程**（不可省略）：
   - 开启 APB2 时钟：RCC_APB2PeriphClockCmd
   - 填充结构体：GPIO_Pin / GPIO_Speed / GPIO_Mode
   - 调用初始化：GPIO_Init
3. **模块化开发**：蜂鸣器、延时各成独立 .c/.h 文件
4. **SysTick 延时**：24 位 LOAD 寄存器，单次装载上限 0xFFFFFF；
   长延时要分段，否则 `ms * fac_ms` 会溢出导致定时错误

## 使用说明
1. 将 5 个文件加入 Keil 工程
2. **蜂鸣器管脚**：野火指南者是 PA8，已在 buzzer.h 中配置好：
   ```c
   #define BUZZER_PORT    GPIOA
   #define BUZZER_PIN     GPIO_Pin_8
   #define BUZZER_RCC     RCC_APB2Periph_GPIOA
   ```
   若用于其他板子，按实际原理图修改以上三行。
3. **驱动电平**：野火指南者用 S8050(NPN) 驱动，高电平响，已设
   `#define BUZZER_ACTIVE_LEVEL 1`。若你的板子是低电平触发，改为 `0` 即可，
   buzzer.c 无需改动。注意：需焊接**有源蜂鸣器**（带极性，通电即响）；无源蜂鸣器需要 PWM 方波驱动。
4. 编译下载，上电即可听到三声。
