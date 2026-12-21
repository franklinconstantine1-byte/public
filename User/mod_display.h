#ifndef MOD_DISPLAY_H
#define MOD_DISPLAY_H
#include "bsp_dht11.h"

void MOD_Display_Task(void *pv);
void MOD_Display_Sample(DHT11_Result_t rc, const DHT11_Raw_t *raw, uint8_t primed);
void MOD_Display_Toggle(void);
#endif
