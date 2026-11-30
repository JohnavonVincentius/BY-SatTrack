#ifndef _LCD_H_
#define _LCD_H_

/*
 * 16x2 HD44780 character LCD behind a PCF8574 I2C backpack (the common
 * "1602 I2C" module). PCF8574 pins: P0=RS P1=RW P2=EN P3=backlight P4..P7=D4..D7.
 *
 * Writes never block the caller: lcd_setLine() only updates a frame buffer,
 * and a background thread pushes changed characters to the panel at
 * LCD_REFRESH_HZ. Safe to call from a real-time control loop.
 *
 * Find the bus / address with: i2cdetect -y -r 1   (usually 0x27 or 0x3F)
 */

#define LCD_COLS        16
#define LCD_ROWS        2
#define LCD_REFRESH_HZ  10

int  lcd_init(const char *bus, int addr);      // e.g. ("/dev/i2c-1", 0x27); 0 on success
void lcd_setLine(int row, const char *text);   // pads / truncates to LCD_COLS
void lcd_clear(void);
void lcd_backlight(int on);
void lcd_cleanup(void);                        // flushes the last frame, stops the thread

#endif
