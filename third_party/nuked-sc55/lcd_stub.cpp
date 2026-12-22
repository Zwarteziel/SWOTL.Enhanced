/* BloodNet Enhanced: no LCD for the emulated Sound Canvas. */
#include "lcd.h"
int lcd_width = 741, lcd_height = 268;
uint32_t lcd_col1 = 0x000000, lcd_col2 = 0x0050c8;
void LCD_SetBackPath(const std::string &) {}
void LCD_Init(void) {}
void LCD_UnInit(void) {}
void LCD_Write(uint32_t, uint8_t) {}
void LCD_Enable(uint32_t) {}
bool LCD_QuitRequested() { return false; }
void LCD_Sync(void) {}
void LCD_Update(void) {}
