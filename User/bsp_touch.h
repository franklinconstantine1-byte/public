#ifndef BSP_TOUCH_H
#define BSP_TOUCH_H

#include <stdint.h>

/* JP8 XPT2046, 320x240. One caller: the LCD task. */
void BSP_Touch_Init(void);
uint8_t BSP_Touch_Down(void);
/* Returns 1 only for an uninterrupted, valid sample in display coordinates. */
uint8_t BSP_Touch_Read(uint16_t *x, uint16_t *y);

#endif
