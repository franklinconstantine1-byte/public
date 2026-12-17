#include "bsp_dht11.h"
#include "app_config.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_exti.h"
#include "misc.h"
#include "FreeRTOS.h"
#include "task.h"

/* PE6 / EXTI6。一个应答起点、40 个数据位起点、一个结束低电平起点。
 * 只捕获下降沿，减少上拉速度对 0/1 判决的影响。中断只记时，任务解码。 */
#define DHT11_EDGES       42u
#define DHT11_DWT_CTRL    (*(volatile uint32_t *)0xE0001000u)
#define DHT11_CYCLES      (*(volatile uint32_t *)0xE0001004u)
#define DHT11_US(us)      ((uint32_t)(us) * (configCPU_CLOCK_HZ / 1000000u))

#if DHT11_EXTI_PRIO >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY
#error "DHT11 EXTI must not be masked by FreeRTOS BASEPRI"
#endif
#if configTICK_RATE_HZ != 1000
#error "DHT11 start and capture windows require a 1 ms tick"
#endif

static volatile uint32_t s_edge[DHT11_EDGES];
static volatile uint8_t s_count;

static void DHT11_PinMode(GPIOMode_TypeDef mode)
{
    GPIO_InitTypeDef gpio;
    gpio.GPIO_Pin   = DHT11_PIN;
    gpio.GPIO_Mode  = mode;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_Init(DHT11_PORT, &gpio);
}

void BSP_DHT11_Init(void)
{
    NVIC_InitTypeDef nvic;

    RCC_APB2PeriphClockCmd(DHT11_GPIO_RCC | RCC_APB2Periph_AFIO, ENABLE);
    DHT11_PinMode(GPIO_Mode_IPU);
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DHT11_DWT_CTRL |= 1u;    /* 启用 CYCCNT，不清零其他模块共用的计数器 */

    EXTI->IMR  &= ~DHT11_EXTI_LINE;
    GPIO_EXTILineConfig(DHT11_EXTI_PORT, DHT11_EXTI_PIN);
    EXTI->RTSR &= ~DHT11_EXTI_LINE;
    EXTI->FTSR |= DHT11_EXTI_LINE;
    EXTI->PR    = DHT11_EXTI_LINE;

    nvic.NVIC_IRQChannel = EXTI9_5_IRQn;
    nvic.NVIC_IRQChannelPreemptionPriority = DHT11_EXTI_PRIO;
    nvic.NVIC_IRQChannelSubPriority = 0u;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&nvic);
}

/* 优先级高于内核临界区阈值。禁止在这里调用 RTOS API 或打印。 */
void EXTI9_5_IRQHandler(void)
{
    uint32_t now = DHT11_CYCLES;
    uint8_t n;

    if ((EXTI->PR & EXTI->IMR & DHT11_EXTI_LINE) != 0u)
    {
        EXTI->PR = DHT11_EXTI_LINE;
        n = s_count;
        if (n < DHT11_EDGES)
        {
            s_edge[n] = now;
            s_count = (uint8_t)(n + 1u);
        }
        else
        {
            s_count = DHT11_EDGES + 1u;   /* 记录多余边沿，防止越界 */
            EXTI->IMR &= ~DHT11_EXTI_LINE;
        }
    }
}

/* DHT11 手册表 7：应答低+高 158..180 us；数据低+高分别为
 * 73..85 us (0)、118..132 us (1)。为边沿抖动留余量，中间保留拒判区。
 * 周期差先做 uint32_t 减法，允许一次 CYCCNT 回绕。 */
static DHT11_Result_t DHT11_Decode(uint32_t released, DHT11_Raw_t *raw)
{
    DHT11_Raw_t frame = {{0u}};
    uint32_t dt;
    uint8_t i;
    uint8_t bit;
    uint8_t sum;

    if (s_count == 0u)
    {
        return DHT11_ERR_NO_ACK;
    }
    if (s_count < 2u || (uint32_t)(s_edge[0] - released) > DHT11_US(100))
    {
        return DHT11_ERR_ACK_TIMING;
    }
    dt = s_edge[1] - s_edge[0];
    if (dt < DHT11_US(140) || dt > DHT11_US(200))
    {
        return DHT11_ERR_ACK_TIMING;
    }
    if (s_count < DHT11_EDGES)
    {
        return DHT11_ERR_INCOMPLETE;
    }
    if (s_count > DHT11_EDGES)
    {
        return DHT11_ERR_TIMING;
    }

    for (i = 0u; i < 40u; ++i)
    {
        dt = s_edge[i + 2u] - s_edge[i + 1u];
        if (dt >= DHT11_US(60) && dt <= DHT11_US(95))
        {
            bit = 0u;
        }
        else if (dt >= DHT11_US(105) && dt <= DHT11_US(145))
        {
            bit = 1u;
        }
        else
        {
            return DHT11_ERR_TIMING;
        }
        frame.data[i / 8u] = (uint8_t)((frame.data[i / 8u] << 1) | bit);
    }

    sum = (uint8_t)(frame.data[0] + frame.data[1] + frame.data[2] + frame.data[3]);
    if (frame.data[4] != sum)
    {
        return DHT11_ERR_CHECKSUM;
    }
    *raw = frame;
    return DHT11_OK;
}

DHT11_Result_t BSP_DHT11_Read(DHT11_Raw_t *raw)
{
    uint32_t start;
    uint32_t released;
    uint32_t low;

    if (raw == 0)
    {
        return DHT11_ERR_ARGUMENT;
    }
    if ((DHT11_PORT->IDR & DHT11_PIN) == 0u)
    {
        return DHT11_ERR_BUS_LOW;
    }

    DHT11_PinMode(GPIO_Mode_Out_OD);
    taskENTER_CRITICAL();
    DHT11_PORT->BRR = DHT11_PIN;
    start = DHT11_CYCLES;
    taskEXIT_CRITICAL();
    vTaskDelay(pdMS_TO_TICKS(DHT11_START_LOW_MS));

    /* 总线仍低时丢弃主机自己的下降沿。先开捕获再释放，避免错过应答。
     * 临界区只保护几次寄存器访问，两个 vTaskDelay 都在临界区外。 */
    taskENTER_CRITICAL();
    s_count = 0u;
    EXTI->PR = DHT11_EXTI_LINE;
    EXTI->IMR |= DHT11_EXTI_LINE;
    released = DHT11_CYCLES;
    DHT11_PORT->BSRR = DHT11_PIN;
    DHT11_PinMode(GPIO_Mode_IPU);
    taskEXIT_CRITICAL();

    vTaskDelay(pdMS_TO_TICKS(DHT11_CAPTURE_MS));
    EXTI->IMR &= ~DHT11_EXTI_LINE;
    EXTI->PR = DHT11_EXTI_LINE;
    low = released - start;
    if (low < DHT11_US(18000) || low > DHT11_US(30000))
    {
        return DHT11_ERR_START;
    }
    if ((DHT11_PORT->IDR & DHT11_PIN) == 0u)
    {
        return DHT11_ERR_BUS_LOW;
    }
    return DHT11_Decode(released, raw);
}
