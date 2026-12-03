#pragma once

#include <stdint.h>
#include <stdbool.h>

// 鱼鹰 YDP213H001：122×250，控制器坐标。横过来拿是固件里的旋转，不是这里的宽高。
static constexpr int LCD_W = 122;
static constexpr int LCD_H = 250;

bool st7305_is_on();
bool st7305_on();
void st7305_off();

// 0 或 3。已经点亮时会重新上下电。
void st7305_set_spi_mode(uint8_t mode);
uint8_t st7305_spi_mode();

void st7305_set_invert(bool invert);
bool st7305_inverted();

void st7305_clear(bool black);
void st7305_pixel(int x, int y, bool black);
bool st7305_get(int x, int y);
const uint8_t *st7305_fb(int *len);   // 帧缓存（调试用）
void st7305_text(int x, int y, const char *s, int scale, bool black);
void st7305_flush();
void st7305_tick();                   // 刷屏静止后自动切 LPM，降低强光近看抖动与静态功耗
