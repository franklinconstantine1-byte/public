#ifndef MOD_MQTT_H
#define MOD_MQTT_H
#include <stdint.h>
#include "lcd_ui.h"

void MOD_Mqtt_Task(void *pv);
/* Keep rendering and timekeeping in the original LCD task. */
int MOD_Display_FlashWindow(void);
void MOD_Display_Snapshot(LCD_View *v);
void MOD_Display_SetPage(uint8_t n);
void MOD_Clock_SetSeconds(uint32_t seconds);
void MOD_IrqCtrl_SetLED(uint8_t n);   /* 0=off, 1..7=K1 colors */
uint8_t MOD_IrqCtrl_LED(void);
#endif
