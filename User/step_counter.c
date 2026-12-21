/* 50 Hz 三轴合加速度计步。用整数滤波，避免 M3 软件浮点开销。 */
#include "step_counter.h"
#include "bsp_mpu6050.h"
#include <string.h>

#define HIGH_LEVEL  (MPU6050_LSB_PER_G * 9 / 100)
#define LOW_LEVEL   (MPU6050_LSB_PER_G * 3 / 100)
#define MIN_STEP_MS 280u
#define MAX_STEP_MS 1300u
#define WARMUP      15u

static int32_t magnitude(const int16_t xyz[3])
{
    uint32_t n = 0u, root = 0u, bit = 1u << 30;
    unsigned i;
    /* 每项平方最多 2^30，以无符号 32 位相加。 */
    for (i = 0u; i < 3u; ++i)
    {
        int32_t a = xyz[i];
        n += (uint32_t)(a * a);
    }
    while (bit)
    {
        if (n >= root + bit)
        {
            n -= root + bit;
            root = (root >> 1) + bit;
        }
        else { root >>= 1; }
        bit >>= 2;
    }
    return (int32_t)root;
}

void StepCounter_Resume(StepCounter *s)
{
    uint32_t saved = s->total;
    memset(s, 0, sizeof(*s));
    s->total = saved;
}

static void peak(StepCounter *s, uint32_t now)
{
    uint32_t dt = now - s->lastPeak;
    uint32_t add;
    if (s->run && dt < MIN_STEP_MS) { return; }
    s->lastPeak = now;
    if (!s->run)
    {
        s->run = 1u;
        return;
    }
    if (s->run == 1u)
    {
        s->interval = (uint16_t)dt;
        s->run = 2u;
        return;
    }
    /* 相邻步距相差过大时重新确认节律。已入账的峰不能重复补记。 */
    if (dt * 10u < s->interval * 6u || dt * 10u > s->interval * 16u)
    {
        s->run = (s->run == 2u) ? 2u : 1u;
        s->interval = (uint16_t)dt;
        s->cadence = 0u;
        return;
    }
    /* 连续三个有节律的峰确认起步，首两步一起补计，过滤单次敲击。 */
    add = (s->run == 2u) ? 3u : 1u;
    s->run = 3u;
    s->total = (s->total > 0xFFFFFFFFu - add) ? 0xFFFFFFFFu : s->total + add;
    s->interval = (uint16_t)((3u * s->interval + dt + 2u) / 4u);
    s->cadence = (uint16_t)((60000u + s->interval / 2u) / s->interval);
}

void StepCounter_Push(StepCounter *s, const int16_t xyz[3], uint32_t now)
{
    int32_t mag = magnitude(xyz);
    int32_t motion;
    if (s->warm && now - s->lastSample > 100u) { StepCounter_Resume(s); }
    s->lastSample = now;
    if (!s->warm) { s->gravity = s->filtered = mag; }
    s->filtered += (mag - s->filtered) / 3;
    if (s->warm < WARMUP)
    {
        ++s->warm;
        s->gravity += (s->filtered - s->gravity) / 4;
        s->armed = 1u;
        return;
    }
    s->gravity += (s->filtered - s->gravity) / 40;
    motion = s->filtered - s->gravity;
    if (s->run && now - s->lastPeak > MAX_STEP_MS)
    {
        s->run = 0u;
        s->cadence = 0u;
    }
    if (motion < -LOW_LEVEL) { s->armed = 1u; }
    if (s->armed && motion >= HIGH_LEVEL)
    {
        s->armed = 0u;
        peak(s, now);
    }
}
