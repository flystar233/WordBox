#include "st7305.h"

#include <Arduino.h>
#include <SPI.h>
#include <initializer_list>
#include <string.h>

#include "board.h"
#include "font8x8.h"

// 122x250 ST7305 的显存不是按行的 1bpp。
// 一行地址里上下两行像素挤在同一个字节：bit7/6 是第 0 列的上下点，bit5/4 是第 1 列，以此类推。
// 列地址 0x19..0x23 共 11 格，每格 3 字节 = 33 字节；可见的 122 列从第 10 个像素开始。
static constexpr int kBytesPerRow = 33;
static constexpr int kRows = LCD_H / 2;
static constexpr int kBufSize = kBytesPerRow * kRows;
static constexpr int kXOffset = 10;

static uint8_t fb[kBufSize];
static bool s_on = false;
static bool s_spi = false;
static bool s_invert = false;
static bool s_lpm = false;
static uint32_t s_flush_ms = 0;
static constexpr uint32_t kLpmDelayMs = 600;   // 切词后保持 HPM 600ms，让液晶完全翻透清干净残影再进 LPM
// 0xBB：LPM 帧率。0x4F 偏慢，换页后要好几帧才收敛，能看到浅色拖影；调高缩短收敛时间。
#ifndef WC_LPM_RATE
#define WC_LPM_RATE 0x6F
#endif
static uint8_t s_mode = 0;

static void signals_low() {
    const int pins[] = {PIN_LCD_MOSI, PIN_LCD_SCLK, PIN_LCD_CS, PIN_LCD_DC, PIN_LCD_RST};
    for (int pin : pins) {
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
    }
}

static void wr(uint8_t cmd, const uint8_t *data, size_t n) {
    SPI.beginTransaction(SPISettings(8000000, MSBFIRST, s_mode == 3 ? SPI_MODE3 : SPI_MODE0));
    digitalWrite(PIN_LCD_DC, LOW);
    digitalWrite(PIN_LCD_CS, LOW);
    SPI.transfer(cmd);
    digitalWrite(PIN_LCD_CS, HIGH);
    if (n && data) {
        digitalWrite(PIN_LCD_DC, HIGH);
        digitalWrite(PIN_LCD_CS, LOW);
        while (n) {
            size_t chunk = n > 256 ? 256 : n;
            SPI.transferBytes((uint8_t *)data, nullptr, chunk);
            data += chunk;
            n -= chunk;
        }
        digitalWrite(PIN_LCD_CS, HIGH);
    }
    SPI.endTransaction();
}

static void cmd(uint8_t c, std::initializer_list<uint8_t> data = {}) {
    wr(c, data.size() ? data.begin() : nullptr, data.size());
}

// 同尺寸 122×250 ST7305 模组能点亮的初始化。对比度不对先改 C0 的两个字节（可试 0x12, 0x0A）。
static void init_panel() {
    cmd(0xD6, {0x17, 0x02});
    cmd(0xD1, {0x01});
    cmd(0xC0, {0x0E, 0x05});
    cmd(0xC1, {0x3C, 0x3E, 0x3C, 0x3C});
    cmd(0xC2, {0x23, 0x21, 0x23, 0x23});
    cmd(0xC4, {0x5A, 0x5C, 0x5A, 0x5A});
    cmd(0xC5, {0x37, 0x35, 0x37, 0x37});
    cmd(0xD8, {0xA6, 0xE9});
    cmd(0xB2, {0x15});
    cmd(0xB3, {0xE5, 0xF6, 0x17, 0x77, 0x77, 0x77, 0x77, 0x77, 0x77, 0x71});
    cmd(0xB4, {0x05, 0x46, 0x77, 0x77, 0x77, 0x77, 0x76, 0x45});
    cmd(0x62, {0x32, 0x03, 0x1F});
    cmd(0xB7, {0x13});
    cmd(0xB0, {0x3F});
    cmd(0x11);
    delay(10);
    cmd(0xC9, {0x00});
    cmd(0x36, {0x48});
    cmd(0x3A, {0x11});
    cmd(0xB9, {0x20});
    cmd(0xB8, {0x29});
    cmd(0x2A, {0x19, 0x23});
    cmd(0x2B, {0x00, 0x7C});
    cmd(0x35, {0x00});
    cmd(0xD0, {0xFF});
    cmd(0x38);
    cmd(0x29);
    cmd(0x20);
    cmd(0xBB, {WC_LPM_RATE});
    cmd(0x38);
    delay(300);
    cmd(0xC1, {0x3C, 0x3E, 0x3C, 0x3C});
    cmd(0xC2, {0x23, 0x21, 0x23, 0x23});
    cmd(0xC4, {0x5A, 0x5C, 0x5A, 0x5A});
    cmd(0xC5, {0x37, 0x35, 0x37, 0x37});
    cmd(0xC9, {0x00});
    cmd(0x29);
    delay(20);
    if (s_invert) cmd(0x21);
}

bool st7305_is_on() { return s_on; }

uint8_t st7305_spi_mode() { return s_mode; }

bool st7305_inverted() { return s_invert; }

bool st7305_on() {
    if (s_on) return true;

    // 解除 RTC 域里的 GPIO 锁存，再给屏上电。
    // 入睡时 deep_sleep_now() 调过 gpio_hold_en(PIN_LCD_PWR) + gpio_deep_sleep_hold_en()，
    // 把屏幕电源脚锁在"断电"电平（高）。烧录走的是 USB-JTAG 复位，**不清 RTC 域**，
    // 锁存会残留到烧录后的第一次启动：此时 digitalWrite(LOW) 不生效，屏幕一直没电 → 全黑无内容。
    // 按 reset 键走 EN 脚，会把 RTC 域一起复位，所以"按一下 reset 就好了"。
    // 这里在驱动内部自己做一遍解除，不依赖调用方，任何启动路径都安全。
    gpio_deep_sleep_hold_dis();
    gpio_hold_dis((gpio_num_t)PIN_LCD_PWR);
    gpio_hold_dis((gpio_num_t)PIN_AMP_EN);

    signals_low();
    pinMode(PIN_LCD_PWR, OUTPUT);
    // 先保证彻底断电一小会儿，再上电：让屏内部电荷泵和复位电路回到确定状态。
    digitalWrite(PIN_LCD_PWR, HIGH);
    delay(30);
    digitalWrite(PIN_LCD_PWR, LOW);
    delay(50);

    pinMode(PIN_LCD_CS, OUTPUT);
    pinMode(PIN_LCD_DC, OUTPUT);
    pinMode(PIN_LCD_RST, OUTPUT);
    digitalWrite(PIN_LCD_CS, HIGH);
    digitalWrite(PIN_LCD_DC, HIGH);
    digitalWrite(PIN_LCD_RST, HIGH);
    delay(10);
    digitalWrite(PIN_LCD_RST, LOW);
    delay(20);
    digitalWrite(PIN_LCD_RST, HIGH);
    delay(20);

    SPI.begin(PIN_LCD_SCLK, -1, PIN_LCD_MOSI, -1);
    s_spi = true;
    init_panel();
    s_on = true;
    s_lpm = false;
    s_flush_ms = millis();
    st7305_clear(false);
    st7305_flush();
    return true;
}

void st7305_off() {
    if (s_on && s_spi) {
        if (s_lpm) {
            cmd(0x38);
            s_lpm = false;
        }
        cmd(0x28);
        delay(5);
        cmd(0x10);
        delay(10);
    }
    if (s_spi) {
        SPI.end();
        s_spi = false;
    }
    signals_low();
    pinMode(PIN_LCD_PWR, OUTPUT);
    digitalWrite(PIN_LCD_PWR, HIGH);
    s_on = false;
    s_lpm = false;
}

void st7305_set_spi_mode(uint8_t mode) {
    s_mode = mode == 3 ? 3 : 0;
    if (!s_on) return;
    st7305_off();
    st7305_on();
}

void st7305_set_invert(bool invert) {
    s_invert = invert;
    if (s_on) cmd(invert ? 0x21 : 0x20);
}

void st7305_pixel(int x, int y, bool black) {
    if ((unsigned)x >= (unsigned)LCD_W || (unsigned)y >= (unsigned)LCD_H) return;
    int px = x + kXOffset;
    int pos = (y / 2) * kBytesPerRow + (px / 4);
    int bit = 7 - ((px & 3) * 2 + (y & 1));
    if (black) fb[pos] |= (uint8_t)(1u << bit);
    else fb[pos] &= (uint8_t)~(1u << bit);
}

const uint8_t *st7305_fb(int *len) {
    if (len) *len = sizeof fb;
    return fb;
}

bool st7305_get(int x, int y) {
    if ((unsigned)x >= (unsigned)LCD_W || (unsigned)y >= (unsigned)LCD_H) return false;
    int px = x + kXOffset;
    int pos = (y / 2) * kBytesPerRow + (px / 4);
    int bit = 7 - ((px & 3) * 2 + (y & 1));
    return (fb[pos] >> bit) & 1;
}

void st7305_clear(bool black) {
    memset(fb, 0, sizeof fb);
    if (!black) return;
    for (int y = 0; y < LCD_H; y++) {
        for (int x = 0; x < LCD_W; x++) st7305_pixel(x, y, true);
    }
}

void st7305_text(int x, int y, const char *s, int scale, bool black) {
    if (!s) return;
    if (scale < 1) scale = 1;
    while (*s) {
        unsigned char ch = (unsigned char)*s++;
        if (ch < 0x20 || ch > 0x7E) ch = '?';
        const uint8_t *glyph = font8x8[ch - 0x20];
        for (int row = 0; row < 8; row++) {
            uint8_t bits = glyph[row];
            for (int col = 0; col < 8; col++) {
                if (!(bits & (1u << col))) continue;
                for (int sy = 0; sy < scale; sy++) {
                    for (int sx = 0; sx < scale; sx++) {
                        st7305_pixel(x + col * scale + sx, y + row * scale + sy, black);
                    }
                }
            }
        }
        x += 8 * scale;
    }
}

void st7305_flush() {
    if (!s_on) return;
    // LPM(0x39) 下直接写显存是可靠的，不必先切回 HPM：切模式时内部升压要重建，
    // 画面会整体发灰一下，这是之前“按键先灰后亮”的来源。实测直接写没有丢数据。
    static const uint8_t col[] = {0x19, 0x23};
    static const uint8_t row[] = {0x00, 0x7C};
    wr(0x2A, col, 2);
    wr(0x2B, row, 2);
    // 试过“先写整帧背景色再写内容”清残影：残影确实消失，但 LPM 帧率低，白帧必须
    // 被完整扫描一次才会被覆盖，换页时会明显一闪。权衡后选择不闪、接受轻微拖影。
    wr(0x2C, fb, sizeof fb);
    s_flush_ms = millis();
}

void st7305_tick() {
    if (!s_on || s_lpm) return;
    if (millis() - s_flush_ms >= kLpmDelayMs) {
        cmd(0x39);  // 静止后切入 LPM 低频保持，减轻强光近看抖动并降低功耗
        s_lpm = true;
    }
}
