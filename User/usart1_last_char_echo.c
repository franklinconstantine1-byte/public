/*
 * STM32F103ZE, USART1 on PA9 (TX) and PA10 (RX), 115200 8N1.
 * One reply per burst. An RX gap of 10 ms ends the burst.
 * Examples: ABC -> C, 41 00 FF -> FF, 41 0D 0A -> 0A (hex).
 *
 * Standalone main for the STM32F10x HD startup and system_stm32f10x.c.
 * SysTick is dedicated to the idle timeout. No IRQ or string buffer is used.
 */
#include "stm32f10x.h"

#define BAUD_RATE         115200u
#define RX_IDLE_MS        10u
#define RX_ERRORS         (USART_SR_ORE | USART_SR_FE | USART_SR_NE | USART_SR_PE)

#if RX_IDLE_MS < 1 || RX_IDLE_MS > 233
#error "RX_IDLE_MS must fit the 24-bit SysTick timer at 72 MHz."
#endif

static void uart_init(void)
{
    uint32_t pclk2;
    uint32_t prescaler;
    uint32_t pins;

    SystemCoreClockUpdate();
    pclk2 = SystemCoreClock;
    prescaler = (RCC->CFGR & RCC_CFGR_PPRE2) >> 11;
    if (prescaler >= 4u) {
        pclk2 >>= prescaler - 3u;
    }

    RCC->APB2ENR |= RCC_APB2ENR_IOPAEN | RCC_APB2ENR_USART1EN;
    (void)RCC->APB2ENR;
    /* PA9 alternate function push-pull, 10 MHz. PA10 input with pull-up. */
    GPIOA->BSRR = GPIO_BSRR_BS10;
    pins = GPIOA->CRH;
    pins &= ~(GPIO_CRH_MODE9 | GPIO_CRH_CNF9 | GPIO_CRH_MODE10 | GPIO_CRH_CNF10);
    GPIOA->CRH = pins | GPIO_CRH_MODE9_0 | GPIO_CRH_CNF9_1 | GPIO_CRH_CNF10_1;

    USART1->CR1 = 0u;
    USART1->CR2 = 0u;
    USART1->CR3 = 0u;
    USART1->BRR = (uint16_t)((pclk2 + BAUD_RATE / 2u) / BAUD_RATE);

    SysTick->CTRL = 0u;
    SysTick->LOAD = (SystemCoreClock / 1000u) * RX_IDLE_MS - 1u;
    SysTick->VAL = 0u;
    SysTick->CTRL = SysTick_CTRL_CLKSOURCE_Msk | SysTick_CTRL_ENABLE_Msk;
    USART1->CR1 = USART_CR1_UE | USART_CR1_TE | USART_CR1_RE;
}

int main(void)
{
    char last = 0;
    int pending = 0;  /* 0x00 is a valid byte, so track availability separately. */

    uart_init();
    for (;;) {
        uint16_t status = USART1->SR;

        if ((status & RX_ERRORS) != 0u) {
            /* Reading SR then DR clears the error. Never echo a stale byte. */
            (void)USART1->DR;
            pending = 0;
        } else if ((status & USART_SR_RXNE) != 0u) {
            last = (char)(USART1->DR & 0xffu);
            SysTick->VAL = 0u;  /* Restart the gap timer and clear COUNTFLAG. */
            pending = 1;
        } else if (pending && (status & USART_SR_TXE) != 0u &&
                   (SysTick->CTRL & SysTick_CTRL_COUNTFLAG_Msk) != 0u) {
            USART1->DR = (unsigned char)last;
            pending = 0;
        }
    }
}
