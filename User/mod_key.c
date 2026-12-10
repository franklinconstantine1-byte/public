#include "mod_key.h"

/* =========================================================================
 * mod_key.c  两路按键各自独立状态机（原版 Key_Pressed 算法原样保留）
 * ========================================================================= */

typedef struct
{
    unsigned char stable;        /* 已确认的稳定状态：1 = 按下 */
    unsigned char cand;          /* 待确认状态 */
    uint32_t      changed;       /* cand 变化时刻 */
    unsigned char (*read)(void); /* 读取函数，屏蔽硬件差异 */
} KeyState_t;

static KeyState_t s_key1;
static KeyState_t s_key2;

/* 返回 1 表示检测到一次"按下"动作（上升沿，且不是重复按住） */
static unsigned char KeyPressedEdge(KeyState_t *k)
{
    unsigned char cur;
    uint32_t      now;

    cur = k->read();
    now = BSP_GetTick();

    if (cur != k->cand)                      /* 状态变化：重新计时 */
    {
        k->cand    = cur;
        k->changed = now;
    }
    else if ((uint32_t)(now - k->changed) >= DEBOUNCE_MS &&
             cur != k->stable)              /* 稳定 20ms 且确实变了 */
    {
        k->stable = cur;
        if (cur != 0u)
        {
            return 1u;
        }
    }
    return 0u;
}

void MOD_Key_Init(void)
{
    s_key1.read    = BSP_Key1_IsPressed;
    s_key1.stable  = 0u;
    s_key1.cand    = 0u;
    s_key1.changed = 0u;

    s_key2.read    = BSP_Key2_IsPressed;
    s_key2.stable  = 0u;
    s_key2.cand    = 0u;
    s_key2.changed = 0u;
}

KeyEvt_t MOD_Key_Scan(void)
{
    KeyEvt_t evt = KEY_EVT_NONE;

    /* 两个 if 而不是 else if：同一次扫描里两键都能被处理 */
    if (KeyPressedEdge(&s_key1) != 0u)
    {
        evt |= KEY_EVT_K1;
    }
    if (KeyPressedEdge(&s_key2) != 0u)
    {
        evt |= KEY_EVT_K2;
    }
    return evt;
}
