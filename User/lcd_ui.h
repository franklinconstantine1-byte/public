#ifndef LCD_UI_H
#define LCD_UI_H
#include <stdint.h>

enum { LCD_WAIT, LCD_OK, LCD_ERROR };
typedef struct
{
    uint32_t seconds;
    int16_t temp10;
    uint16_t rh10;
    uint8_t status;
    uint8_t page;
} LCD_View;

void LCD_UI_Render(const LCD_View *view);
uint8_t LCD_UI_PageHit(uint16_t x, uint16_t y);
#endif
