#ifndef STEP_COUNTER_H
#define STEP_COUNTER_H

#include <stdint.h>

/* 首次使用前清零。时间单位 ms，输入为 MPU-6050 +/-4g 三轴原始值。 */
typedef struct
{
    uint32_t total, lastSample, lastPeak;
    int32_t filtered, gravity;
    uint16_t interval, cadence;
    uint8_t warm, armed, run;
} StepCounter;

void StepCounter_Resume(StepCounter *s);  /* 保留本次上电以来的步数 */
void StepCounter_Push(StepCounter *s, const int16_t xyz[3], uint32_t now);

#endif
