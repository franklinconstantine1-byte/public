#include "mod_display.h"
#include "mod_clock.h"
#include "bsp_lcd.h"
#include "bsp_touch.h"
#include "lcd_ui.h"
#include "FreeRTOS.h"
#include "task.h"

/* 单写入任务，跨任务仅交换快照。采集和按键不等待刷屏。 */
static LCD_View s_view;
#if APP_MQTT
#include "mod_mqtt.h"
#include "bsp.h"
static volatile uint32_t sample_tick;
int MOD_Display_FlashWindow(void)
{
    return BSP_GetTick()-sample_tick<1400u;
}
void MOD_Display_Snapshot(LCD_View *v)
{
    taskENTER_CRITICAL();
    *v=s_view;
    taskEXIT_CRITICAL();
}
void MOD_Display_SetPage(uint8_t n)
{
    taskENTER_CRITICAL();
    if (n < PAGE_COUNT) { s_view.page = n; }
    taskEXIT_CRITICAL();
}
#endif

void MOD_Display_Toggle(void)
{
    taskENTER_CRITICAL();
    s_view.page = (uint8_t)((s_view.page + 1u) % PAGE_COUNT);
    taskEXIT_CRITICAL();
}

void MOD_Display_Steps(uint32_t count, uint16_t cadence, uint8_t online)
{
    taskENTER_CRITICAL();
    s_view.steps = count;
    s_view.cadence = cadence;
    s_view.stepStatus = online ? LCD_OK : LCD_ERROR;
    taskEXIT_CRITICAL();
}

void MOD_Display_Sample(DHT11_Result_t rc, const DHT11_Raw_t *raw, uint8_t primed)
{
    int16_t t = 0;
    uint16_t h = 0u;
    uint8_t status = LCD_ERROR;
    if (rc == DHT11_OK && raw != 0)
    {
        if (!primed) { status = LCD_WAIT; }
        else if (raw->data[1] <= 9u && (raw->data[3] & 127u) <= 9u)
        {
            t = (int16_t)(raw->data[2] * 10u + (raw->data[3] & 127u));
            if (raw->data[3] & 128u) { t = (int16_t)-t; }
            h = (uint16_t)(raw->data[0] * 10u + raw->data[1]);
            if (h <= 1000u && t >= -999 && t <= 999) { status = LCD_OK; }
        }
    }
    taskENTER_CRITICAL();
    s_view.temp10 = t;
    s_view.rh10 = h;
    s_view.status = status;
#if APP_MQTT
    sample_tick=BSP_GetTick();
#endif
    taskEXIT_CRITICAL();
}

/* 10 ms 轮询。连续两次落在按钮内才翻页；按住或从外部滑入均不重复触发。
 * 上电、触摸无效或命中后，都等连续三次松手才接受下一次点击。 */
static uint8_t page_pressed(void)
{
    static uint8_t locked = 1u, released, hits;
    uint16_t x, y;
    if (!BSP_Touch_Down())
    {
        hits = 0u;
        if (released < 3u && ++released == 3u) { locked = 0u; }
        return 0u;
    }
    released = 0u;
    if (locked) { return 0u; }
    if (!BSP_Touch_Read(&x, &y) || !LCD_UI_PageHit(x, y))
    {
        locked = 1u;
        return 0u;
    }
    if (++hits < 2u) { return 0u; }
    locked = 1u;
    return 1u;
}

void MOD_Display_Task(void *pv)
{
    LCD_View view;
    uint8_t first = 1u;
    unsigned poll;
    (void)pv;
    MOD_Clock_Init();
    BSP_LCD_Init();
    BSP_Touch_Init();
    for (;;)
    {
        taskENTER_CRITICAL();
        view = s_view;
        taskEXIT_CRITICAL();
        view.seconds = MOD_Clock_Now();
#if APP_MQTT
        taskENTER_CRITICAL();
        s_view.seconds=view.seconds;
        taskEXIT_CRITICAL();
#endif
        LCD_UI_Render(&view);
        if (first) { BSP_LCD_Backlight(1u); first = 0u; }
        /* 保留原来约 40 ms 的刷新间隔，按中按钮时立即重绘。 */
        for (poll = 0u; poll < 4u; ++poll)
        {
            vTaskDelay(pdMS_TO_TICKS(10u));
            if (page_pressed()) { MOD_Display_Toggle(); break; }
        }
    }
}
