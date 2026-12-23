#if APP_MQTT
/* Guide board U11. PB8 and PB9 both go high in operation. No RTOS calls in ISR. */
#include "bsp_esp8266.h"
#include "stm32f10x.h"
#include "stm32f10x_rcc.h"
#include "stm32f10x_gpio.h"
#include "stm32f10x_usart.h"
#include "misc.h"
#include "FreeRTOS.h"
#include "task.h"

#define RX_MASK 4095u
static volatile uint8_t rx[RX_MASK+1u];
static volatile unsigned rd, wr, damaged;

void ESP_Init(void)
{
    GPIO_InitTypeDef g;
    USART_InitTypeDef u;
    NVIC_InitTypeDef n;
    RCC_APB2PeriphClockCmd(RCC_APB2Periph_GPIOB, ENABLE);
    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART3, ENABLE);
    GPIO_ResetBits(GPIOB, GPIO_Pin_8 | GPIO_Pin_9);
    g.GPIO_Speed = GPIO_Speed_50MHz;
    g.GPIO_Mode = GPIO_Mode_Out_PP;
    g.GPIO_Pin = GPIO_Pin_8 | GPIO_Pin_9;
    GPIO_Init(GPIOB, &g);
    g.GPIO_Mode = GPIO_Mode_AF_PP;
    g.GPIO_Pin = GPIO_Pin_10;
    GPIO_Init(GPIOB, &g);
    g.GPIO_Mode = GPIO_Mode_IN_FLOATING;
    g.GPIO_Pin = GPIO_Pin_11;
    GPIO_Init(GPIOB, &g);
    USART_StructInit(&u);
    u.USART_BaudRate = 115200;
    USART_Init(USART3, &u);
    n.NVIC_IRQChannel = USART3_IRQn;
    n.NVIC_IRQChannelPreemptionPriority = 6u;
    n.NVIC_IRQChannelSubPriority = 0u;
    n.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&n);
    USART_ITConfig(USART3, USART_IT_RXNE, ENABLE);
    USART_Cmd(USART3, ENABLE);
}

void USART3_IRQHandler(void)
{
    unsigned status = USART3->SR;
    unsigned next = (wr + 1u) & RX_MASK;
    uint8_t byte = (uint8_t)USART3->DR;
    if ((status & (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)) || next == rd)
        damaged = 1;
    else if (status & USART_SR_RXNE) { rx[wr] = byte; wr = next; }
}

void ESP_Reset(uint8_t asserted)
{
    if (asserted) GPIO_ResetBits(GPIOB, GPIO_Pin_8 | GPIO_Pin_9);
    else GPIO_SetBits(GPIOB, GPIO_Pin_8 | GPIO_Pin_9);
    taskENTER_CRITICAL();
    rd = wr;
    damaged = 0;
    taskEXIT_CRITICAL();
}

int ESP_Receive(void)
{
    int b;
    if (damaged) return -2;
    if (rd == wr) return -1;
    b = rx[rd];
    rd = (rd + 1u) & RX_MASK;
    return b;
}

int ESP_Transmit(const uint8_t *p, unsigned n)
{
    TickType_t start = xTaskGetTickCount();
    while (n--)
    {
        while (!(USART3->SR & USART_SR_TXE))
        {
            if (xTaskGetTickCount() - start > pdMS_TO_TICKS(250u)) return 0;
        }
        USART3->DR = *p++;
    }
    return 1;
}
#else
typedef int bsp_esp8266_disabled;
#endif
