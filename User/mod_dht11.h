#ifndef MOD_DHT11_H
#define MOD_DHT11_H

/* 在 DHT11 任务中初始化。每次 Task 调用处理一帧，等待期间让出 CPU。
 * 首次等待和帧间隔由 main.c 的 vTaskDHT11 控制。 */
void MOD_DHT11_Init(void);
void MOD_DHT11_Task(void);

#endif
