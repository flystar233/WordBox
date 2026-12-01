#pragma once

// 三按键版单词机。串口不要占用 GPIO20 / GPIO21。
static constexpr int PIN_KEY_UP = 0;      // SW1，上
static constexpr int PIN_KEY_MENU = 1;    // SW6，菜单
static constexpr int PIN_KEY_DOWN = 2;    // SW3，下。strapping，板上 10k 上拉
static constexpr int PIN_VBAT = 3;        // 电池 1M/1M 分压
static constexpr int PIN_LCD_MOSI = 4;
static constexpr int PIN_LCD_SCLK = 5;
static constexpr int PIN_LCD_CS = 6;
static constexpr int PIN_LCD_DC = 7;
static constexpr int PIN_LCD_PWR = 8;     // 低电平给屏上电
static constexpr int PIN_LCD_RST = 10;
static constexpr int PIN_AMP_EN = 20;     // 高电平开 NS4150B
static constexpr int PIN_AUD = 21;        // SDM，载波 1MHz
