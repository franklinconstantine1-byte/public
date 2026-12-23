#ifndef MQTT_SETUP_H
#define MQTT_SETUP_H
#include <stdint.h>
typedef struct {
    char ssid[33], wifi[64], host[16], secret[33];
} NetworkConfig;
uint8_t Setup_Byte(uint8_t b);  /* USB UART, suppress provisioning frames */
int Setup_Load(NetworkConfig *dst);   /* only called by the network task */
int Setup_Pending(void);
int Setup_Commit(NetworkConfig *dst);
void Setup_Log(const char *s);
#if GUIDE_BOARD_TLS
int Setup_Cloud(void);
const char *Setup_Secret(void);
int Setup_ReserveBoot(void);
#endif
#endif
