#ifndef BSP_MPU6050_H
#define BSP_MPU6050_H

#include <stdint.h>

/* 指南者 JP5: SCL=PB6, SDA=PB7。仅由计步任务调用。 */
#define MPU6050_LSB_PER_G 8192   /* AFS_SEL=1, +/-4 g */
uint8_t BSP_MPU6050_Init(void);
uint8_t BSP_MPU6050_Read(int16_t xyz[3]);

#endif
