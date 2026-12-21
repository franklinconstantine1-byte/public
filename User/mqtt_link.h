#ifndef MQTT_LINK_H
#define MQTT_LINK_H
#include "mqtt_setup.h"
#include <stdint.h>
/* MQTT 3.1.1, clean session, QoS 0. Independent of USART framing. */
int Link_Connect(uint8_t *out, const char *secret);
int Link_Subscribe(uint8_t *out);
int Link_State(uint8_t *out, const char *json);
void Link_Clear(void);
int Link_Rx(uint8_t byte);  /* negative on protocol error */
unsigned Link_Phase(void); /* 0 before CONNACK, 1 before SUBACK, 2 online */
void Link_PingSent(void);
int Link_PingPending(void);
int MQTT_Command(const char *name, const char *value);
#endif
