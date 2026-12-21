#ifndef BSP_ESP8266_H
#define BSP_ESP8266_H
#include <stdint.h>
void ESP_Init(void);
void ESP_Reset(uint8_t asserted);
int ESP_Receive(void);   /* -1=empty, -2=line error or overrun */
int ESP_Transmit(const uint8_t *data, unsigned size);
#endif
