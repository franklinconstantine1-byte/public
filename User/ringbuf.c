#include "ringbuf.h"

/* =========================================================================
 * ringbuf.c  单生产者 / 单消费者环形字节队列实现
 *
 * 设计要点：
 *   - "留一个空位"策略：head == tail 表示空；
 *     若 (head + 1) % CAP == tail 表示满，此时拒绝写入。
 *   - 队列满时返回 0（丢弃新字节），调用方可据此统计丢包数，
 *     绝不原地等待，保证中断里 push 不会卡住。
 *   - 单生产者 / 单消费者，仅靠 volatile 下标保证可见性，
 *     无需关中断或加锁。
 * ========================================================================= */

/* 容量限制 2..65535：太小无法区分空/满；太大超出 uint16_t 下标范围。 */
#if RINGBUF_CAPACITY < 2 || RINGBUF_CAPACITY > 65535
#error "RINGBUF_CAPACITY must be in [2, 65535]."
#endif

static uint16_t RingBuf_Next(uint16_t i)
{
    i++;
    if (i >= (uint16_t)RINGBUF_CAPACITY)
    {
        i = 0u;
    }
    return i;
}

void RingBuf_Reset(RingBuf_t *r)
{
    r->head = 0u;
    r->tail = 0u;
}

unsigned char RingBuf_Push(RingBuf_t *r, uint8_t byte)
{
    uint16_t next = RingBuf_Next(r->head);

    if (next == r->tail)          /* 满：丢弃新字节，绝不等待 */
    {
        return 0u;
    }
    r->buf[r->head] = byte;
    r->head = next;
    return 1u;
}

unsigned char RingBuf_Pop(RingBuf_t *r, uint8_t *byte)
{
    if (r->tail == r->head)       /* 空 */
    {
        return 0u;
    }
    *byte = r->buf[r->tail];
    r->tail = RingBuf_Next(r->tail);
    return 1u;
}

uint16_t RingBuf_Count(const RingBuf_t *r)
{
    /* head / tail 各只读一次到局部变量，避免计数过程中被中断改写。
     * 用分支计算而非 (head - tail) % CAP：head 先减 tail 若得到负差，
     * 会先被截成 uint16_t 再取模，非 2 次幂容量时会算错（见测试回绕用例）。 */
    uint16_t h = r->head;
    uint16_t t = r->tail;
    return (h >= t) ? (uint16_t)(h - t)
                    : (uint16_t)(h + (uint16_t)RINGBUF_CAPACITY - t);
}
