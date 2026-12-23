#ifndef GUIDE_TLS_H
#define GUIDE_TLS_H
#include <stdint.h>
#define GUIDE_HOST_IP "8.130.146.196"
#define GUIDE_TLS_PORT 8883
int Guide_Seed(const uint8_t seed[32], unsigned boot);
void Guide_Wipe(void);
void Guide_Close(void);
int Guide_Open(void);
int Guide_Handshake(void);
int Guide_Write(const uint8_t *buf, unsigned len);
int Guide_Read(void);
int Guide_Feed(uint8_t b);
int Guide_Raw(const uint8_t *buf, unsigned len);
uint32_t Guide_UTC(void);
void Guide_SetUTC(uint32_t utc);
#endif
