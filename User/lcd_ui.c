/* LCD 320x240。静态图案逐行解码，动态数字覆盖到 8 行 RGB565 缓冲。
 * 只有换页才重绘全屏。相同状态下不向 FSMC 写数据。 */
#include "lcd_ui.h"
#include "bsp_lcd.h"

typedef struct
{
    uint16_t offset;
    int8_t left, top;
    uint8_t w, h, step;
} Glyph;
#include "lcd_art.h"
#include "lcd_button.h"
#include "lcd_steps_art.h"

#define WIDTH       BSP_LCD_WIDTH
#define ROWS        8u
#define WHITE       0xF7DFu
#define ORANGE      0xFD6Eu
#define AQUA        0x66FAu
#define DIM         0x6C32u
#define CLOCK_ZERO  0u
#define COLON       10u
#define VALUE_ZERO  11u
#define POINT       21u
#define MINUS       22u
#define DEGREE      23u
#define CELSIUS     24u
#define PERCENT     25u

static uint16_t tile[ROWS * WIDTH];

static void row(uint16_t *dest, const uint16_t *runs, const uint16_t *index, unsigned y)
{
    unsigned i, n;
    for (i = index[y]; i < index[y + 1u]; i += 2u)
    {
        n = runs[i];
        while (n--) { *dest++ = runs[i + 1u]; }
    }
}

static uint16_t mix(uint16_t src, uint16_t dst, unsigned a)
{
    unsigned z = 15u - a;
    unsigned r = ((src >> 11) * a + (dst >> 11) * z + 7u) / 15u;
    unsigned g = (((src >> 5) & 63u) * a + ((dst >> 5) & 63u) * z + 7u) / 15u;
    unsigned b = ((src & 31u) * a + (dst & 31u) * z + 7u) / 15u;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

/* 三页共用同一按钮，触摸边界与每行可见的圆角轮廓一致。 */
#define BUTTON_X  152u
#define BUTTON_Y  201u
#define BUTTON_W   98u
#define BUTTON_H   36u
#define BUTTON_FG  0x0945u

static unsigned button_inset(unsigned line)
{
    static const uint8_t inset[] = { 7u, 5u, 3u, 2u, 2u, 1u, 1u };
    if (line >= BUTTON_H / 2u) { line = BUTTON_H - 1u - line; }
    return line < sizeof(inset) ? inset[line] : 0u;
}

uint8_t LCD_UI_PageHit(uint16_t x, uint16_t y)
{
    unsigned edge;
    if (y < BUTTON_Y || y >= BUTTON_Y + BUTTON_H) { return 0u; }
    edge = button_inset(y - BUTTON_Y);
    return (uint8_t)(x >= BUTTON_X + edge && x < BUTTON_X + BUTTON_W - edge);
}

static void page_button(uint16_t *dst, unsigned y)
{
    unsigned edge, i, a;
    if (y < BUTTON_Y || y >= BUTTON_Y + BUTTON_H) { return; }
    y -= BUTTON_Y;
    edge = button_inset(y);
    dst += BUTTON_X;
    for (i = edge; i < BUTTON_W - edge; ++i) { dst[i] = AQUA; }
    if (y < (BUTTON_H - LABEL_H) / 2u || y >= (BUTTON_H + LABEL_H) / 2u) { return; }
    y -= (BUTTON_H - LABEL_H) / 2u;
    dst += (BUTTON_W - LABEL_W) / 2u;
    for (i = 0u; i < LABEL_W; ++i)
    {
        a = page_label[y][i / 2u];
        a = (i & 1u) ? a & 15u : a >> 4;
        if (a) { dst[i] = mix(BUTTON_FG, AQUA, a); }
    }
}

static unsigned glyph(unsigned code, unsigned x, int base, uint16_t color)
{
    const Glyph *g = &fonts[code];
    int start = base - g->top;
    int y;
    unsigned a, n, i;
    uint16_t *d;
    for (y = start < 0 ? -start : 0; y < g->h && y + start < (int)ROWS; ++y)
    {
        d = tile + (start + y) * WIDTH + x + g->left;
        n = (unsigned)y * g->w;
        for (i = 0u; i < g->w; ++i, ++n)
        {
            a = alpha[g->offset + n / 2u];
            a = (n & 1u) ? a & 15u : a >> 4;
            if (a) { d[i] = mix(color, d[i], a); }
        }
    }
    return x + g->step;
}

static void clock_line(uint32_t seconds, int base)
{
    unsigned i, n, x = 16u;
    unsigned div = 3600u;
    for (i = 0u; i < 3u; ++i)
    {
        n = seconds / div;
        seconds %= div;
        div /= 60u;
        x = glyph(CLOCK_ZERO + n / 10u, x, base, WHITE);
        x = glyph(CLOCK_ZERO + n % 10u, x, base, WHITE);
        if (i != 2u) { x = glyph(COLON, x, base, AQUA); }
    }
}

static void measurement(unsigned x, int base, int v, uint8_t valid, uint8_t temp)
{
    unsigned color = temp ? ORANGE : AQUA;
    unsigned n = (unsigned)(v < 0 ? -v : v);
    if (!valid)
    {
        x = glyph(MINUS, x, base, DIM);
        x = glyph(MINUS, x, base, DIM);
        x = glyph(POINT, x, base, DIM);
        x = glyph(MINUS, x, base, DIM);
    }
    else
    {
        if (v < 0) { x = glyph(MINUS, x, base, WHITE); }
        if (n >= 1000u) { x = glyph(VALUE_ZERO + 1u, x, base, WHITE); }
        if (n >= 100u) { x = glyph(VALUE_ZERO + n / 100u % 10u, x, base, WHITE); }
        x = glyph(VALUE_ZERO + n / 10u % 10u, x, base, WHITE);
        x = glyph(POINT, x, base, WHITE);
        x = glyph(VALUE_ZERO + n % 10u, x, base, WHITE);
    }
    x += 4u;
    if (temp)
    {
        x = glyph(DEGREE, x, base - 13, (uint16_t)color);
        (void)glyph(CELSIUS, x, base - 13, (uint16_t)color);
    }
    else { (void)glyph(PERCENT, x, base - 13, (uint16_t)color); }
}

/* 原两页背景内含双页指示器，按当前页重新画三个标记。 */
static void footer(uint16_t *dst, unsigned y, uint8_t page)
{
    unsigned i, j, w, edge;
    uint16_t bg;
    if (page == PAGE_QUOTE && y >= 208u && y < 230u)
    { row(dst + 8, quoteHint, quoteHintStart, y - 208u); }
    page_button(dst, y);
    if (y < 216u || y >= 222u) { return; }
    bg = dst[310];
    for (i = 260u; i < 306u; ++i) { dst[i] = bg; }
    edge = (y == 216u || y == 221u) ? 1u : 0u;
    dst += 260;
    for (j = 0u; j < PAGE_COUNT; ++j)
    {
        w = (page == j) ? 18u : 6u;
        for (i = edge; i < w - edge; ++i)
        { dst[i] = (page == j) ? AQUA : 0x42EBu; }
        dst += w + 6u;
    }
}

static void steps_row(uint16_t *dst, unsigned y, const LCD_View *v)
{
    if (y >= 200u) { row(dst, home, homeStart, y); return; }
    row(dst, stepsBase, stepsBaseStart, y);
    /* 七位及以上给数字让出右上角，最多支持十位 uint32_t。 */
    if (v->steps < 1000000u && y >= 4u && y < 96u)
    { row(dst + 198, stepsTrail, stepsTrailStart, y - 4u); }
    if (y >= 144u && y < 184u)
    {
        if (v->stepStatus == LCD_OK) { row(dst + 178, stepsOn, stepsOnStart, y - 144u); }
        else if (v->stepStatus == LCD_ERROR) { row(dst + 178, stepsOff, stepsOffStart, y - 144u); }
        else { row(dst + 178, stepsInit, stepsInitStart, y - 144u); }
    }
}

static unsigned decimal(uint32_t value, int base, unsigned zero)
{
    uint32_t div = 1u;
    unsigned x = 17u;
    while (value / div >= 10u) { div *= 10u; }
    do
    {
        x = glyph(zero + value / div, x, base, WHITE);
        value %= div;
        div /= 10u;
    } while (div);
    return x;
}

static void steps_numbers(const LCD_View *v, unsigned y)
{
    unsigned x, i;
    if (y >= 48u && y < 88u)
    {
        x = decimal(v->steps, 82 - (int)y, CLOCK_ZERO);
        for (i = 0u; i < ROWS; ++i)
        {
            if (y + i >= 61u && y + i < 85u)
            { row(tile + i * WIDTH + x + 4u, stepsUnit, stepsUnitStart, y + i - 61u); }
        }
    }
    if (y >= 144u && y < 184u)
    {
        if (v->stepStatus == LCD_OK)
        { (void)decimal(v->cadence, 176 - (int)y, VALUE_ZERO); }
        else
        {
            x = glyph(MINUS, 17u, 176 - (int)y, DIM);
            (void)glyph(MINUS, x, 176 - (int)y, DIM);
        }
    }
}

void LCD_UI_Render(const LCD_View *view)
{
    static LCD_View prev;
    static uint8_t ready;
    unsigned y, i, j;
    uint16_t *dst;
    uint8_t full = (uint8_t)(!ready || view->page != prev.page);
    uint8_t status = (uint8_t)(view->status != prev.status);
    uint8_t numbers = (uint8_t)(status || view->temp10 != prev.temp10 || view->rh10 != prev.rh10);
    uint8_t timeChanged = (uint8_t)(view->seconds != prev.seconds);
    uint8_t countChanged = (uint8_t)(view->steps != prev.steps);
    uint8_t trailChanged = (uint8_t)((view->steps < 1000000u) != (prev.steps < 1000000u));
    uint8_t rateChanged = (uint8_t)(view->cadence != prev.cadence || view->stepStatus != prev.stepStatus);
    if (!full && (view->page == PAGE_QUOTE ||
        (view->page == PAGE_HOME && !numbers && !timeChanged) ||
        (view->page == PAGE_STEPS && !countChanged && !rateChanged))) { return; }
    for (y = 0u; y < BSP_LCD_HEIGHT; y += ROWS)
    {
        if (!full && view->page == PAGE_STEPS)
        {
            if (!(trailChanged && y < 96u) &&
                !(countChanged && y >= 48u && y < 88u) &&
                !(rateChanged && y >= 144u && y < 184u)) { continue; }
        }
        else if (!full && !(status && y < 40u && y >= 8u)
            && !(timeChanged && y >= 40u && y < 88u)
            && !(numbers && y >= 136u && y < 184u)) { continue; }
        for (i = 0u; i < ROWS; ++i)
        {
            dst = tile + i * WIDTH;
            j = y + i;
            if (view->page == PAGE_STEPS) { steps_row(dst, j, view); }
            else if (view->page == PAGE_QUOTE) { row(dst, quote, quoteStart, j); }
            else { row(dst, home, homeStart, j); }
            if (full && j >= 200u) { footer(dst, j, view->page); }
            if (view->page == PAGE_HOME && j >= 12u && j < 36u)
            {
                if (view->status == LCD_OK) { row(dst + 16, live, liveStart, j - 12u); }
                else if (view->status == LCD_ERROR) { row(dst + 16, fault, faultStart, j - 12u); }
                else { row(dst + 16, waiting, waitingStart, j - 12u); }
            }
        }
        if (view->page == PAGE_STEPS) { steps_numbers(view, y); }
        else if (view->page == PAGE_HOME)
        {
            if (y >= 40u && y < 88u) { clock_line(view->seconds % 86400u, 78 - (int)y); }
            if (y >= 136u && y < 184u)
            {
                measurement(17u, 175 - (int)y, view->temp10, view->status == LCD_OK, 1u);
                measurement(176u, 175 - (int)y, view->rh10, view->status == LCD_OK, 0u);
            }
        }
        BSP_LCD_Blit(0u, (uint16_t)y, WIDTH, ROWS, tile);
    }
    prev = *view;
    ready = 1u;
}
