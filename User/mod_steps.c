#include "mod_steps.h"
#include "bsp_mpu6050.h"
#include "step_counter.h"
#include "mod_display.h"
#include "FreeRTOS.h"
#include "task.h"

#if configTICK_RATE_HZ != 1000
#error Step timestamps require a 1 ms FreeRTOS tick
#endif

void MOD_Steps_Task(void *pv)
{
    StepCounter counter = {0};
    int16_t xyz[3];
    TickType_t wake;
    unsigned misses;
    (void)pv;
    vTaskDelay(pdMS_TO_TICKS(150u));
    for (;;)
    {
        if (BSP_MPU6050_Init())
        {
            StepCounter_Resume(&counter);
            wake = xTaskGetTickCount();
            misses = 0u;
            for (;;)
            {
                if (BSP_MPU6050_Read(xyz))
                {
                    misses = 0u;
                    StepCounter_Push(&counter, xyz, (uint32_t)xTaskGetTickCount());
                    MOD_Display_Steps(counter.total, counter.cadence, 1u);
                }
                else if (++misses >= 3u) { break; }
                if (xTaskDelayUntil(&wake, pdMS_TO_TICKS(20u)) == pdFALSE)
                {
                    /* 长时间抢占后不连续补采同一帧。 */
                    vTaskDelay(pdMS_TO_TICKS(20u));
                    wake = xTaskGetTickCount();
                }
            }
        }
        MOD_Display_Steps(counter.total, 0u, 0u);
        vTaskDelay(pdMS_TO_TICKS(1000u));
    }
}
