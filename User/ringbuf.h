#ifndef RINGBUF_H
#define RINGBUF_H

/* =========================================================================
 * ringbuf.h  单生产者 / 单消费者环形字节队列
 *
 * 通用 FIFO：任意字节流（串口收、串口发）复用同一套实现。
 *   - 单生产者 / 单消费者，索引用 volatile，无需互斥锁；
 *     队列满时丢弃新字节（宁可丢一个，也绝不让中断卡住）。
 *   - 用"留一个空位"区分空和满：容量为 N 的队列实际最多存 N-1 字节，
 *     因此容量必须 >= 2，见 ringbuf.c 里的编译期保护。
 *   - 无 malloc、无库依赖，仅依赖容量宏 RINGBUF_CAPACITY。
 * ========================================================================= */

#include <stdint.h>

/* 每个队列实例的容量（字节），满时实际可存 RINGBUF_CAPACITY - 1 */
#if APP_MQTT
#define RINGBUF_CAPACITY  512u  /* complete provisioning frame plus input margin */
#else
#define RINGBUF_CAPACITY  64u
#endif

typedef struct
{
    volatile uint8_t buf[RINGBUF_CAPACITY];  /* 存放字节的数组 */
    volatile uint16_t head;                  /* 写入端下标 */
    volatile uint16_t tail;                  /* 读出端下标 */
} RingBuf_t;

void          RingBuf_Reset(RingBuf_t *r);
unsigned char RingBuf_Push(RingBuf_t *r, uint8_t byte);  /* 满返回 0 */
unsigned char RingBuf_Pop(RingBuf_t *r, uint8_t *byte);  /* 空返回 0 */
uint16_t      RingBuf_Count(const RingBuf_t *r);          /* 当前已存字节数 */

#endif /* RINGBUF_H */
