#include "mod_sos.h"
#include "bsp.h"

/* =========================================================================
 * mod_sos.c  SOS 报警状态机（18 段序列，与原版数值完全一致）
 * ========================================================================= */

typedef struct
{
    unsigned char on;      /* 1 = 响，0 = 静音 */
    uint16_t      ms;      /* 该段持续时间 */
} SOS_SEG;

static const SOS_SEG SOS_SEQ[] =
{
    {1, SOS_DIT_MS},      {0, SOS_SYM_GAP_MS},
    {1, SOS_DIT_MS},      {0, SOS_SYM_GAP_MS},
    {1, SOS_DIT_MS},      {0, SOS_CHAR_GAP_MS},     /* S = ... */

    {1, SOS_DAH_MS},      {0, SOS_SYM_GAP_MS},
    {1, SOS_DAH_MS},      {0, SOS_SYM_GAP_MS},
    {1, SOS_DAH_MS},      {0, SOS_CHAR_GAP_MS},     /* O = --- */

    {1, SOS_DIT_MS},      {0, SOS_SYM_GAP_MS},
    {1, SOS_DIT_MS},      {0, SOS_SYM_GAP_MS},
    {1, SOS_DIT_MS},      {0, SOS_CYCLE_GAP_MS}     /* S = ... + 轮间隔 */
};

#define SOS_SEG_COUNT  (sizeof(SOS_SEQ) / sizeof(SOS_SEQ[0]))

typedef struct
{
    unsigned char run;
    unsigned char idx;
    uint32_t      next;
} SosCtx_t;

static SosCtx_t s_sos;

void MOD_SOS_Init(void)
{
    s_sos.run  = 0u;
    s_sos.idx  = 0u;
    s_sos.next = 0u;
    BSP_BeepOff();
}

void MOD_SOS_Start(void)
{
    if (s_sos.run != 0u)
    {
        return;
    }
    s_sos.run  = 1u;
    s_sos.idx  = 0u;
    s_sos.next = BSP_GetTick();     /* 立即开始第一声 */
}

void MOD_SOS_Stop(void)
{
    if (s_sos.run == 0u)
    {
        return;
    }
    s_sos.run = 0u;
    s_sos.idx = 0u;
    BSP_BeepOff();                  /* 退出时归还硬件 */
}

unsigned char MOD_SOS_IsRunning(void)
{
    return s_sos.run;
}

void MOD_SOS_Task(void)
{
    uint32_t now;

    if (s_sos.run == 0u || !BSP_TimeReached(s_sos.next))
    {
        return;
    }

    now = BSP_GetTick();

    if (SOS_SEQ[s_sos.idx].on != 0u)
    {
        BSP_BeepOn();
    }
    else
    {
        BSP_BeepOff();
    }
    s_sos.next = now + SOS_SEQ[s_sos.idx].ms;

    s_sos.idx++;
    if (s_sos.idx >= (unsigned char)SOS_SEG_COUNT)
    {
        s_sos.idx = 0u;             /* 循环播放 */
    }
}
