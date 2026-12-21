#ifndef MOD_CLOCK_H
#define MOD_CLOCK_H
#include <stdint.h>
void MOD_Clock_Init(void);
uint32_t MOD_Clock_Now(void); /* LCD task only, local seconds since midnight */
void MOD_Clock_Rx(uint8_t byte); /* echo task only */
#endif
