// 单词机上机自检（PlatformIO + Arduino）。
//
//   cd firmware/bringup
//   pio run -t upload
//   pio device monitor
//
// 日志走 USB Serial/JTAG。不要按住「下」键再上电，GPIO2 拉低会进不了正常启动。
// 屏上只有英文：点阵字库还没进这版测试程序。

#include <Arduino.h>
#include <WiFi.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_flash.h"
#include "esp_rom_gpio.h"
#include "esp_sleep.h"
#include "esp_timer.h"
#include "soc/gpio_sig_map.h"

#include "board.h"
#include "font8x8.h"
#include "st7305.h"

#if __has_include(<driver/sdm.h>)
#define HAVE_SDM_V5 1
#include "driver/sdm.h"
#elif __has_include(<driver/sigmadelta.h>)
#define HAVE_SDM_V5 0
#include "driver/sigmadelta.h"
#else
#error "需要 Arduino-ESP32 的 sigma-delta 驱动（platform espressif32 6.x / core 3.x）"
#endif

static int g_rot = 1;
static int g_pending = -1;
static char g_flash[16] = "FLASH ??";
static char g_bat[16] = "BAT ??";
static char g_keys[16] = "KEYS ??";
static char g_wifi[16] = "WIFI ??";

static int take_key() {
    if (g_pending >= 0) {
        int c = g_pending;
        g_pending = -1;
        return c;
    }
    if (Serial.available()) return Serial.read();
    return -1;
}

// 计时期间只收货不打断：存一个键，图案照常走完，键在后面的主循环里执行。
static void wait_ms(uint32_t ms) {
    uint32_t t = millis();
    while (millis() - t < ms) {
        if (g_pending < 0 && Serial.available()) g_pending = Serial.read();
        delay(10);
    }
}

static int view_w() { return (g_rot & 1) ? LCD_H : LCD_W; }
static int view_h() { return (g_rot & 1) ? LCD_W : LCD_H; }

static void map_xy(int x, int y, int *ox, int *oy) {
    switch (g_rot & 3) {
    case 0:
        *ox = x;
        *oy = y;
        break;
    case 1:
        *ox = y;
        *oy = LCD_H - 1 - x;
        break;
    case 2:
        *ox = LCD_W - 1 - x;
        *oy = LCD_H - 1 - y;
        break;
    default:
        *ox = LCD_W - 1 - y;
        *oy = x;
        break;
    }
}

static void lpix(int x, int y, bool black) {
    if (x < 0 || y < 0 || x >= view_w() || y >= view_h()) return;
    int px, py;
    map_xy(x, y, &px, &py);
    st7305_pixel(px, py, black);
}

static void ltext(int x, int y, const char *s, int scale, bool black) {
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
                        lpix(x + col * scale + sx, y + row * scale + sy, black);
                    }
                }
            }
        }
        x += 8 * scale;
    }
}

static void show_ui(const char *a, const char *b, const char *c, const char *d) {
    if (!st7305_is_on()) return;
    st7305_clear(false);
    int scale = view_w() >= 200 ? 2 : 1;
    int step = 8 * scale + 6;
    int y = 6;
    if (a) ltext(4, y, a, scale, true);
    y += step;
    if (b) ltext(4, y, b, scale, true);
    y += step;
    if (c) ltext(4, y, c, scale, true);
    y += step;
    if (d) ltext(4, y, d, scale, true);
    st7305_flush();
}

static void release_holds() {
    gpio_deep_sleep_hold_dis();
    gpio_hold_dis((gpio_num_t)PIN_AMP_EN);
    gpio_hold_dis((gpio_num_t)PIN_AUD);
    gpio_hold_dis((gpio_num_t)PIN_LCD_PWR);
}

static void pins_safe() {
    pinMode(PIN_AMP_EN, OUTPUT);
    digitalWrite(PIN_AMP_EN, LOW);
    pinMode(PIN_AUD, OUTPUT);
    digitalWrite(PIN_AUD, LOW);
    pinMode(PIN_LCD_PWR, OUTPUT);
    digitalWrite(PIN_LCD_PWR, HIGH);
    const int lcd[] = {PIN_LCD_MOSI, PIN_LCD_SCLK, PIN_LCD_CS, PIN_LCD_DC, PIN_LCD_RST};
    for (int pin : lcd) {
        pinMode(pin, OUTPUT);
        digitalWrite(pin, LOW);
    }
    pinMode(PIN_KEY_UP, INPUT_PULLUP);
    pinMode(PIN_KEY_MENU, INPUT_PULLUP);
    pinMode(PIN_KEY_DOWN, INPUT_PULLUP);
}

static const char *reset_name(esp_reset_reason_t reason) {
    switch (reason) {
    case ESP_RST_POWERON: return "上电";
    case ESP_RST_EXT: return "外部复位";
    case ESP_RST_SW: return "软件复位";
    case ESP_RST_PANIC: return "崩溃";
    case ESP_RST_INT_WDT: return "中断看门狗";
    case ESP_RST_TASK_WDT: return "任务看门狗";
    case ESP_RST_WDT: return "看门狗";
    case ESP_RST_DEEPSLEEP: return "深睡唤醒";
    case ESP_RST_BROWNOUT: return "欠压";
    default: return "其他";
    }
}

static void help() {
    Serial.println();
    Serial.println("命令: a全部  f Flash读写往返  v电池  d屏幕  p屏电源  s喇叭  k按键  w Wi-Fi");
    Serial.println("      z深睡(侧键唤醒)  r旋转  i反色  m SPI模式0/3  h帮助");
    Serial.println("充电红灯和 RESET 不进 GPIO：插 USB 时左端红灯亮=在充电；按 RESET 会重开。");
    Serial.println("画面方向不对按 r，实心块转到左上角为止。对比度差改 st7305.cpp 里的 C0。");
    Serial.println();
}

static void report_wake() {
    uint64_t status = esp_sleep_get_gpio_wakeup_status();
    Serial.print("[PASS] 深睡唤醒，脚:");
    if (status & (1ULL << PIN_KEY_UP)) Serial.print(" 上");
    if (status & (1ULL << PIN_KEY_MENU)) Serial.print(" 菜单");
    if (status & (1ULL << PIN_KEY_DOWN)) Serial.print(" 下");
    if (!status) Serial.print(" (状态为空)");
    Serial.println();
}

// rw = false 只读 ID 和容量，不擦写；自动流程走这个。
// rw = true 额外做末尾 4KB 的擦写往返（有备份回写），按 f 才跑。
static void test_flash(bool rw) {
    uint32_t id = 0;
    esp_err_t err = esp_flash_read_id(NULL, &id);
    if (err != ESP_OK) {
        Serial.printf("[FAIL] flash 读 ID: %s\n", esp_err_to_name(err));
        snprintf(g_flash, sizeof g_flash, "FLASH FAIL");
        return;
    }
    id &= 0xFFFFFF;
    const char *name = "未知";
    bool known = false;
    if (id == 0xEF4018) {
        name = "W25Q128";
        known = true;
    } else if (id == 0xC84018) {
        name = "GD25Q128";
        known = true;
    }

    uint32_t phys = 0;
    err = esp_flash_get_physical_size(NULL, &phys);
    uint32_t configured = ESP.getFlashChipSize();
    Serial.printf("[INFO] flash JEDEC %06X %s  物理 %uKB  编译配置 %uKB\n",
                  id, name, phys / 1024, configured / 1024);
    if (err != ESP_OK || phys != 16u * 1024u * 1024u) {
        Serial.println("[FAIL] flash 容量不是 16MB");
        snprintf(g_flash, sizeof g_flash, "FLASH FAIL");
        return;
    }
    if (configured != phys) {
        Serial.println("[WARN] 编译配置的 Flash 大小和芯片不一致，检查 platformio.ini");
    }

    if (!rw) {
        if (!known) {
            Serial.println("[WARN] flash 能读，但 JEDEC 不是 W25Q128 / GD25Q128");
            snprintf(g_flash, sizeof g_flash, "FLASH WARN");
            return;
        }
        Serial.println("[PASS] flash（只读，按 f 做读写往返）");
        snprintf(g_flash, sizeof g_flash, "FLASH OK");
        return;
    }

    uint32_t off = phys - 4096;
    static uint8_t backup[4096];
    static uint8_t probe[256];
    static uint8_t readback[256];
    err = esp_flash_read(NULL, backup, off, sizeof backup);
    if (err != ESP_OK) {
        Serial.printf("[FAIL] flash 读末尾 4KB: %s\n", esp_err_to_name(err));
        snprintf(g_flash, sizeof g_flash, "FLASH FAIL");
        return;
    }
    for (int i = 0; i < 256; i++) probe[i] = (uint8_t)(i * 17 + 0x5A);

    Serial.printf("[INFO] 读写测试在 0x%X，测完会写回\n", off);
    err = esp_flash_erase_region(NULL, off, 4096);
    if (err == ESP_OK) err = esp_flash_write(NULL, probe, off, sizeof probe);
    if (err == ESP_OK) err = esp_flash_read(NULL, readback, off, sizeof readback);
    bool match = err == ESP_OK && memcmp(probe, readback, sizeof probe) == 0;

    esp_err_t restore = esp_flash_erase_region(NULL, off, 4096);
    if (restore == ESP_OK) restore = esp_flash_write(NULL, backup, off, sizeof backup);
    if (restore != ESP_OK) {
        Serial.printf("[FAIL] flash 末尾 4KB 没写回去: %s\n", esp_err_to_name(restore));
    }

    if (!match) {
        Serial.printf("[FAIL] flash 读写不一致: %s\n", err == ESP_OK ? "数据不同" : esp_err_to_name(err));
        snprintf(g_flash, sizeof g_flash, "FLASH FAIL");
        return;
    }
    if (!known) {
        Serial.println("[WARN] flash 能读写，但 JEDEC 不是 W25Q128 / GD25Q128");
        snprintf(g_flash, sizeof g_flash, "FLASH WARN");
        return;
    }
    Serial.println("[PASS] flash");
    snprintf(g_flash, sizeof g_flash, "FLASH OK");
}

static void test_battery() {
    analogReadResolution(12);
    analogSetPinAttenuation(PIN_VBAT, ADC_11db);
    uint32_t acc = 0;
    for (int i = 0; i < 32; i++) {
        acc += analogReadMilliVolts(PIN_VBAT);
        delay(2);
    }
    int pin_mv = (int)(acc / 32);
    int bat_mv = pin_mv * 2;
    Serial.printf("[INFO] 电池 %d.%02d V（ADC 脚 %d mV × 2，1M 分压读数会偏一点）\n",
                  bat_mv / 1000, (bat_mv % 1000) / 10, pin_mv);
    if (bat_mv >= 2800 && bat_mv <= 4400) {
        Serial.println("[PASS] battery");
        snprintf(g_bat, sizeof g_bat, "BAT %d.%02dV", bat_mv / 1000, (bat_mv % 1000) / 10);
        return;
    }
    if (bat_mv < 200) {
        Serial.println("[FAIL] 电池电压接近 0，分压或电池没接上");
    } else {
        Serial.println("[FAIL] 电池电压超出 2.80–4.40 V");
    }
    snprintf(g_bat, sizeof g_bat, "BAT FAIL");
}

static void pattern_solid(bool black, const char *tag) {
    Serial.printf("[LOOK] 全%s\n", tag);
    st7305_clear(black);
    st7305_flush();
    wait_ms(700);
}

static void pattern_checker() {
    Serial.println("[LOOK] 8 像素棋盘格");
    st7305_clear(false);
    for (int y = 0; y < LCD_H; y++) {
        for (int x = 0; x < LCD_W; x++) {
            if (((x / 8) ^ (y / 8)) & 1) st7305_pixel(x, y, true);
        }
    }
    st7305_flush();
    wait_ms(700);
}

static void pattern_frame() {
    Serial.println("[LOOK] 边框。左上实心块是控制器坐标 0,0；整屏平移就改 kXOffset");
    st7305_clear(false);
    for (int x = 0; x < LCD_W; x++) {
        st7305_pixel(x, 0, true);
        st7305_pixel(x, 1, true);
        st7305_pixel(x, LCD_H - 2, true);
        st7305_pixel(x, LCD_H - 1, true);
    }
    for (int y = 0; y < LCD_H; y++) {
        st7305_pixel(0, y, true);
        st7305_pixel(1, y, true);
        st7305_pixel(LCD_W - 2, y, true);
        st7305_pixel(LCD_W - 1, y, true);
    }
    for (int y = 4; y < 18; y++) {
        for (int x = 4; x < 18; x++) st7305_pixel(x, y, true);
    }
    st7305_text(22, 4, "0,0", 2, true);
    st7305_flush();
    wait_ms(900);
}

static void pattern_bars() {
    Serial.println("[LOOK] 每 20 行一条横线");
    st7305_clear(false);
    for (int y = 0; y < LCD_H; y += 20) {
        for (int x = 0; x < LCD_W; x++) st7305_pixel(x, y, true);
    }
    st7305_flush();
    wait_ms(700);
}

static void show_rotation() {
    if (!st7305_is_on()) return;
    st7305_clear(false);
    for (int x = 0; x < view_w(); x++) {
        lpix(x, 0, true);
        lpix(x, view_h() - 1, true);
    }
    for (int y = 0; y < view_h(); y++) {
        lpix(0, y, true);
        lpix(view_w() - 1, y, true);
    }
    for (int y = 2; y < 16; y++) {
        for (int x = 2; x < 16; x++) lpix(x, y, true);
    }
    char buf[12];
    snprintf(buf, sizeof buf, "ROT %d", g_rot & 3);
    ltext(20, 24, buf, 2, true);
    ltext(4, 52, "BOX=0,0", 2, true);
    st7305_flush();
}

static void test_power_cycle() {
    Serial.println("[LOOK] 写出 POWER 后灭约 0.6 秒再亮。灭不掉就是 GPIO8 / Q2");
    st7305_clear(false);
    ltext(4, 40, "POWER", 2, true);
    st7305_flush();
    wait_ms(600);
    st7305_off();
    Serial.println("[LOOK] 现在应全灭");
    wait_ms(600);
    st7305_on();
    st7305_clear(false);
    ltext(4, 40, "POWER ON", 2, true);
    st7305_flush();
    Serial.println("[LOOK] 应重新点亮");
    wait_ms(600);
}

static void test_display() {
    Serial.println("[INFO] 屏上电并初始化 ST7305");
    st7305_on();
    pattern_solid(true, "黑");
    pattern_solid(false, "白");
    pattern_checker();
    pattern_frame();
    pattern_bars();
    Serial.printf("[LOOK] 旋转页 rot=%d，实心块应在拿着时的左上角\n", g_rot & 3);
    show_rotation();
    wait_ms(900);
    test_power_cycle();
}

#if HAVE_SDM_V5
static sdm_channel_handle_t s_sdm = nullptr;

static bool sdm_begin() {
    sdm_config_t cfg = {};
    cfg.clk_src = SDM_CLK_SRC_DEFAULT;
    cfg.gpio_num = (gpio_num_t)PIN_AUD;
    cfg.sample_rate_hz = 8000000; // 载波，不是音频采样率（8MHz 压噪声更好）
    if (sdm_new_channel(&cfg, &s_sdm) != ESP_OK) return false;
    return sdm_channel_enable(s_sdm) == ESP_OK;
}

static void sdm_level(int value) {
    if (value > 127) value = 127;
    if (value < -128) value = -128;
    sdm_channel_set_pulse_density(s_sdm, (int8_t)value);
}

// del_channel 不会把 GPIO 从 SDM 输出矩阵上摘下来，手动接回普通 GPIO 输出。
static void sdm_detach_pin() {
    esp_rom_gpio_connect_out_signal(PIN_AUD, SIG_GPIO_OUT_IDX, false, false);
}

static void sdm_end() {
    if (!s_sdm) return;
    sdm_channel_set_pulse_density(s_sdm, 0);
    sdm_channel_disable(s_sdm);
    sdm_del_channel(s_sdm);
    s_sdm = nullptr;
    sdm_detach_pin();
}
#else
static bool sdm_begin() {
    sigmadelta_config_t cfg = {};
    cfg.channel = SIGMADELTA_CHANNEL_0;
    cfg.sigmadelta_duty = 0;
    cfg.sigmadelta_prescale = 10; // 80MHz / 10 = 8MHz 载波
    cfg.sigmadelta_gpio = PIN_AUD;
    return sigmadelta_config(&cfg) == ESP_OK;
}

static void sdm_level(int value) {
    if (value > 127) value = 127;
    if (value < -128) value = -128;
    sigmadelta_set_duty(SIGMADELTA_CHANNEL_0, value);
}

static void sdm_detach_pin() {
    esp_rom_gpio_connect_out_signal(PIN_AUD, SIG_GPIO_OUT_IDX, false, false);
}

// 老驱动没有反初始化：停掉波形后把脚接回普通 GPIO。
static void sdm_end() {
    sigmadelta_set_duty(SIGMADELTA_CHANNEL_0, 0);
    sdm_detach_pin();
}
#endif

static void play_tone(int freq, int ms, int amp) {
    const int rate = 48000;
    int samples = (int)((int64_t)rate * ms / 1000);
    int64_t t0 = esp_timer_get_time();
    for (int i = 0; i < samples; i++) {
        float s = sinf(6.2831853f * (float)freq * (float)i / (float)rate);
        sdm_level((int)(s * amp));
        int64_t next = t0 + (int64_t)(i + 1) * 1000000 / rate;
        int64_t now = esp_timer_get_time();
        if (now < next) delayMicroseconds((uint32_t)(next - now));
    }
}

static void test_audio() {
    Serial.println("[HEAR] 三声：440Hz 轻、880Hz、1760Hz。没声或发劈都看功放和低通");
    Serial.println("[INFO] SDM 载波 1MHz，音量大约是满幅的 1/4，避开功放增益削顶");
    if (!sdm_begin()) {
        Serial.println("[FAIL] SDM 没起来");
        return;
    }
    sdm_level(0);
    pinMode(PIN_AMP_EN, OUTPUT);
    digitalWrite(PIN_AMP_EN, HIGH);
    delay(40);
    play_tone(440, 280, 4);
    delay(70);
    play_tone(880, 280, 7);
    delay(70);
    play_tone(1760, 220, 7);
    sdm_level(0);
    delay(20);
    digitalWrite(PIN_AMP_EN, LOW);
    sdm_end();
    pinMode(PIN_AUD, OUTPUT);
    digitalWrite(PIN_AUD, LOW);
    Serial.println("[HEAR] 播完。功放已关");
}

static void draw_keys(const bool seen[3]) {
    char a[16], b[16], c[16];
    snprintf(a, sizeof a, "UP   %s", seen[0] ? "OK" : "--");
    snprintf(b, sizeof b, "MENU %s", seen[1] ? "OK" : "--");
    snprintf(c, sizeof c, "DOWN %s", seen[2] ? "OK" : "--");
    show_ui(a, b, c, nullptr);
}

static void test_keys() {
    const int pins[3] = {PIN_KEY_UP, PIN_KEY_MENU, PIN_KEY_DOWN};
    const char *names[3] = {"上 GPIO0", "菜单 GPIO1", "下 GPIO2"};
    bool seen[3] = {};
    bool was_down[3] = {};
    bool armed[3] = {};

    if (!st7305_is_on()) st7305_on();
    Serial.println("[INFO] 20 秒内把上、菜单、下各按一次。按 q 跳过");
    for (int i = 0; i < 3; i++) {
        was_down[i] = digitalRead(pins[i]) == LOW;
        if (was_down[i]) Serial.printf("[WARN] 开始时 %s 已经是按下\n", names[i]);
    }
    draw_keys(seen);

    uint32_t t0 = millis();
    while (millis() - t0 < 20000) {
        int incoming = -1;
        if (g_pending == 'q' || g_pending == 'Q') {
            g_pending = -1;
            incoming = 'q';
        } else if (g_pending < 0 && Serial.available()) {
            incoming = Serial.read();
        }
        if (incoming == 'q' || incoming == 'Q') {
            Serial.println("[INFO] 跳过按键");
            break;
        }
        if (incoming >= 0 && incoming != '\r' && incoming != '\n') g_pending = incoming;
        for (int i = 0; i < 3; i++) {
            bool down = digitalRead(pins[i]) == LOW;
            if (!down) armed[i] = true;
            if (down && armed[i] && !was_down[i]) {
                delay(15);
                if (digitalRead(pins[i]) == LOW) {
                    seen[i] = true;
                    Serial.printf("[INFO] 按下 %s\n", names[i]);
                    draw_keys(seen);
                }
            }
            was_down[i] = digitalRead(pins[i]) == LOW;
        }
        if (seen[0] && seen[1] && seen[2]) break;
        delay(5);
    }

    int n = (seen[0] ? 1 : 0) + (seen[1] ? 1 : 0) + (seen[2] ? 1 : 0);
    snprintf(g_keys, sizeof g_keys, "KEYS %d/3", n);
    if (n == 3) Serial.println("[PASS] keys");
    else Serial.printf("[FAIL] keys 只收到 %d/3\n", n);
    show_ui(g_flash, g_bat, g_keys, g_wifi);
}

static void test_wifi() {
    Serial.println("[INFO] Wi-Fi 扫描，不连接");
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.disconnect();
    delay(100);
    int n = WiFi.scanNetworks(false, true);
    if (n < 0) {
        Serial.printf("[FAIL] Wi-Fi 扫描返回 %d\n", n);
        snprintf(g_wifi, sizeof g_wifi, "WIFI FAIL");
        WiFi.mode(WIFI_OFF);
        return;
    }
    if (n == 0) {
        Serial.println("[WARN] 扫到 0 个 AP。天线、匹配或现场没路由器");
        snprintf(g_wifi, sizeof g_wifi, "WIFI NONE");
        WiFi.scanDelete();
        WiFi.mode(WIFI_OFF);
        return;
    }

    int idx[8];
    int m = 0;
    for (int i = 0; i < n; i++) {
        int rssi = WiFi.RSSI(i);
        if (m < 8) {
            idx[m++] = i;
        } else {
            int weak = 0;
            for (int k = 0; k < m; k++) {
                if (WiFi.RSSI(idx[k]) < WiFi.RSSI(idx[weak])) weak = k;
            }
            if (rssi > WiFi.RSSI(idx[weak])) idx[weak] = i;
        }
    }
    for (int a = 0; a < m; a++) {
        for (int b = a + 1; b < m; b++) {
            if (WiFi.RSSI(idx[b]) > WiFi.RSSI(idx[a])) {
                int tmp = idx[a];
                idx[a] = idx[b];
                idx[b] = tmp;
            }
        }
    }
    Serial.printf("[PASS] Wi-Fi 扫到 %d 个，最强的 %d 个:\n", n, m);
    for (int i = 0; i < m; i++) {
        String ssid = WiFi.SSID(idx[i]);
        if (ssid.length() == 0) ssid = "(hidden)";
        Serial.printf("  %3d dBm  %s\n", WiFi.RSSI(idx[i]), ssid.c_str());
    }
    snprintf(g_wifi, sizeof g_wifi, "WIFI %d AP", n > 99 ? 99 : n);
    WiFi.scanDelete();
    WiFi.mode(WIFI_OFF);
}

static void show_summary() {
    if (!st7305_is_on()) st7305_on();
    show_ui(g_flash, g_bat, g_keys, g_wifi);
}

static void run_all() {
    test_flash(false);
    test_battery();
    test_display();
    test_audio();
    test_keys();
    test_wifi();
    show_summary();
    Serial.println("[INFO] 自动项结束。深睡要用 z，避免串口自己断掉");
}

static void sleep_now() {
    Serial.println("[INFO] 进入深睡。USB 会断，按上或菜单唤醒，然后重新打开监视器");
    Serial.println("[INFO] 别用「下」唤醒：GPIO2 是 strapping，按住唤醒时可能进不了正常启动");
    Serial.flush();
    st7305_off();
    pinMode(PIN_AMP_EN, OUTPUT);
    digitalWrite(PIN_AMP_EN, LOW);
    pinMode(PIN_AUD, OUTPUT);
    digitalWrite(PIN_AUD, LOW);
    WiFi.mode(WIFI_OFF);

    pinMode(PIN_KEY_UP, INPUT_PULLUP);
    pinMode(PIN_KEY_MENU, INPUT_PULLUP);
    pinMode(PIN_KEY_DOWN, INPUT_PULLUP);
    const int keys[] = {PIN_KEY_UP, PIN_KEY_MENU, PIN_KEY_DOWN};
    for (int pin : keys) {
        gpio_sleep_set_direction((gpio_num_t)pin, GPIO_MODE_INPUT);
        gpio_sleep_set_pull_mode((gpio_num_t)pin, GPIO_PULLUP_ONLY);
        gpio_sleep_sel_en((gpio_num_t)pin);
    }

    gpio_set_level((gpio_num_t)PIN_LCD_PWR, 1);
    gpio_set_level((gpio_num_t)PIN_AMP_EN, 0);
    gpio_hold_en((gpio_num_t)PIN_LCD_PWR);
    gpio_hold_en((gpio_num_t)PIN_AMP_EN);
    gpio_deep_sleep_hold_en();

    uint64_t mask = (1ULL << PIN_KEY_UP) | (1ULL << PIN_KEY_MENU) | (1ULL << PIN_KEY_DOWN);
    esp_err_t err = esp_deep_sleep_enable_gpio_wakeup(mask, ESP_GPIO_WAKEUP_GPIO_LOW);
    if (err != ESP_OK) {
        Serial.printf("[FAIL] 深睡唤醒配置: %s\n", esp_err_to_name(err));
        gpio_deep_sleep_hold_dis();
        gpio_hold_dis((gpio_num_t)PIN_LCD_PWR);
        gpio_hold_dis((gpio_num_t)PIN_AMP_EN);
        return;
    }
    delay(50);
    esp_deep_sleep_start();
}

static void handle(char c) {
    if (c == '\r' || c == '\n' || c == ' ') return;
    switch (c) {
    case 'a':
    case 'A':
        run_all();
        break;
    case 'f':
    case 'F':
        test_flash(true);
        show_summary();
        break;
    case 'v':
    case 'V':
        test_battery();
        show_summary();
        break;
    case 'd':
    case 'D':
        test_display();
        break;
    case 'p':
    case 'P':
        if (!st7305_is_on()) st7305_on();
        test_power_cycle();
        break;
    case 's':
    case 'S':
        test_audio();
        break;
    case 'k':
    case 'K':
        test_keys();
        break;
    case 'w':
    case 'W':
        test_wifi();
        show_summary();
        break;
    case 'z':
    case 'Z':
        sleep_now();
        break;
    case 'r':
    case 'R':
        g_rot = (g_rot + 1) & 3;
        Serial.printf("[INFO] 旋转 rot=%d\n", g_rot);
        if (!st7305_is_on()) st7305_on();
        show_rotation();
        break;
    case 'i':
    case 'I':
        st7305_set_invert(!st7305_inverted());
        Serial.printf("[INFO] 反色 %s\n", st7305_inverted() ? "开" : "关");
        break;
    case 'm':
    case 'M': {
        uint8_t mode = st7305_spi_mode() == 0 ? 3 : 0;
        Serial.printf("[INFO] SPI 模式改成 %u，屏幕重新上电\n", mode);
        st7305_set_spi_mode(mode);
        show_rotation();
        break;
    }
    case 'h':
    case 'H':
    case '?':
        help();
        break;
    default:
        Serial.printf("[INFO] 不认识的命令 '%c'\n", c);
        help();
        break;
    }
}

void setup() {
    release_holds();
    pins_safe();
    Serial.begin(115200);
    Serial.setTxTimeoutMs(50);

    uint32_t t = millis();
    while (!Serial && millis() - t < 2500) delay(10);
    delay(200);

    uint64_t mac = ESP.getEfuseMac();
    Serial.println();
    Serial.println("==== 单词机上机自检 ====");
    Serial.printf("复位: %s   CPU %u MHz   MAC %04X%08X\n",
                  reset_name(esp_reset_reason()), ESP.getCpuFreqMHz(),
                  (unsigned)(mac >> 32), (unsigned)mac);
    Serial.println("不要按住「下」键上电。GPIO20/21 是功放，日志只走 USB。");

    if (esp_reset_reason() == ESP_RST_DEEPSLEEP) {
        report_wake();
        help();
        return;
    }
    run_all();
    help();
}

void loop() {
    int c = take_key();
    if (c >= 0) handle((char)c);
}
