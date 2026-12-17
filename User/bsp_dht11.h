#ifndef BSP_DHT11_H
#define BSP_DHT11_H

#include <stdint.h>

/* 湿度整数、小数，温度整数、小数（含符号位），校验和。 */
typedef struct
{
    uint8_t data[5];
} DHT11_Raw_t;

typedef enum
{
    DHT11_OK = 0,
    DHT11_ERR_NO_ACK,       /* 释放总线后未捕获应答下降沿 */
    DHT11_ERR_CHECKSUM,
    DHT11_ERR_BUS_LOW,      /* 总线空闲或收帧结束时持续为低 */
    DHT11_ERR_START,        /* 主机低电平时长超限或周期计数器未运行 */
    DHT11_ERR_ACK_TIMING,   /* 应答不完整或宽度异常 */
    DHT11_ERR_INCOMPLETE,   /* 应答后不足 40 位 */
    DHT11_ERR_TIMING,       /* 数据位间隔异常或多余边沿 */
    DHT11_ERR_ARGUMENT
} DHT11_Result_t;

void BSP_DHT11_Init(void);

/* 仅由 DHT11 任务调用。两段等待期间任务休眠，成功时才更新 raw。 */
DHT11_Result_t BSP_DHT11_Read(DHT11_Raw_t *raw);

#endif
