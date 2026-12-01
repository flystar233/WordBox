// 单词机 MVP 固件：CET4 词库 + 读音，三键翻词，深睡
#include <Arduino.h>
#include <Preferences.h>
#include <esp_sleep.h>
#include <esp_partition.h>
#include <driver/gpio.h>
#include <string.h>

#include "board.h"
#include "db.h"
#include "audio.h"
#include "diag.h"
#include "st7305.h"
#include "font12.h"
#include "font12l.h"
#include "font20.h"

static int g_rot = 1;                    // 拿着时的方向
static int view_w() { return (g_rot & 1) ? LCD_H : LCD_W; }
static int view_h() { return (g_rot & 1) ? LCD_W : LCD_H; }

static void map_xy(int x, int y, int *ox, int *oy) {
    switch (g_rot & 3) {
    case 0: *ox = x; *oy = y; break;
    case 1: *ox = y; *oy = LCD_H - 1 - x; break;
    case 2: *ox = LCD_W - 1 - x; *oy = LCD_H - 1 - y; break;
    default: *ox = LCD_W - 1 - y; *oy = x; break;
    }
}
static void lpix(int x, int y, bool black) {
    if (x < 0 || y < 0 || x >= view_w() || y >= view_h()) return;
    int px, py;
    map_xy(x, y, &px, &py);
    st7305_pixel(px, py, black);
}

// ---------- 点阵字 ----------
static const Glyph *glyph_find(const Glyph *g, int n, uint16_t cp) {
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (g[mid].cp == cp) return &g[mid];
        if (g[mid].cp < cp) lo = mid + 1; else hi = mid - 1;
    }
    return nullptr;
}
static int u8_next(const char *&s) {
    unsigned char c = (unsigned char)*s++;
    if (c < 0x80) return c;
    int n = (c >> 5) == 6 ? 1 : (c >> 4) == 14 ? 2 : (c >> 3) == 30 ? 3 : 0;
    uint32_t cp = c & ((1 << (6 - n)) - 1);
    while (n-- > 0 && *s) cp = (cp << 6) | ((unsigned char)*s++ & 0x3F);
    return (int)cp;
}
static int text_w(const char *s, const Glyph *g, int n) {
    int w = 0;
    while (*s) {
        int cp = u8_next(s);
        const Glyph *gl = glyph_find(g, n, (uint16_t)cp);
        w += gl ? gl->w + 1 : 6;
    }
    return w;
}
static void text_draw(int x, int ybase, const char *s, const Glyph *g, int n, const uint8_t *bits, bool black) {
    while (*s) {
        int cp = u8_next(s);
        const Glyph *gl = glyph_find(g, n, (uint16_t)cp);
        if (!gl) { x += 6; continue; }
        const uint8_t *bm = bits + gl->off;
        int stride = (gl->w + 7) / 8;
        for (int row = 0; row < gl->h; row++) {
            for (int col = 0; col < gl->w; col++) {
                if (bm[row * stride + (col >> 3)] & (0x80 >> (col & 7)))
                    lpix(x + gl->xoff + col, ybase + gl->yoff + row, black);
            }
        }
        x += gl->w + 1;
    }
}

// ---------- 词库状态 ----------
static int g_idx = 0;
static Preferences g_prefs;

#if defined(WC_FB_DUMP) || defined(WC_FB_SCAN)
// 把帧缓存写进 progress 分区第 slot 槽（偏移 4096 + slot*8192），电脑端读出来解码
static void fb_dump(int slot) {
    int len = 0;
    const uint8_t *fb = st7305_fb(&len);
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x42, "progress");
    if (!p || !fb) return;
    uint32_t off = 4096 + slot * 8192;
    audio_lock();
    esp_partition_erase_range(p, off, 4096);
    esp_partition_write(p, off, fb, len);
    audio_unlock();
}
#endif

static void draw_page() {
    const char *w = "", *ph = "", *cn = "";
    if (!db_get(g_idx, &w, &ph, &cn)) return;
    st7305_clear(false);

    text_draw(6, 26, w, font20_glyphs, font20_count, font20_bits, true);
    if (ph && *ph) text_draw(6, 42, ph, font12l_glyphs, font12l_count, font12l_bits, true);

    // 释义换行：最多 3 行，每行按宽度切
    int y = 62, line = 0;
    char buf[256];
    const int maxw = view_w() - 12;
    const char *p = cn;
    while (*p && line < 3) {
        const char *start = p;
        int wpx = 0;
        const char *last_break = nullptr;
        while (*p) {
            const char *q = p;
            int cp = u8_next(q);
            if (cp == '\n') break;
            const Glyph *gl = glyph_find(font12_glyphs, font12_count, (uint16_t)cp);
            int adv = gl ? gl->w + 1 : 6;
            if (wpx + adv > maxw) break;
            wpx += adv;
            if (cp == ' ' || cp == ',' || cp == ';') last_break = p;
            p = q;
        }
        if (*p && *p != '\n' && last_break && last_break > start) p = last_break;
        int len = (int)(p - start);
        if (len > 250) len = 250;
        memcpy(buf, start, len);
        buf[len] = 0;
        text_draw(6, y, buf, font12_glyphs, font12_count, font12_bits, true);
        y += 16;
        line++;
        if (*p == '\n') p++;
        while (*p == ' ') p++;
    }

    // 页脚：序号 / 总数
    char foot[32];
    snprintf(foot, sizeof foot, "%d / %d", g_idx + 1, db_count());
    int fw = text_w(foot, font12_glyphs, font12_count);
    text_draw(view_w() - 6 - fw, view_h() - 4, foot, font12_glyphs, font12_count, font12_bits, true);
    st7305_flush();
#if defined(WC_FB_DUMP) || defined(WC_FB_SCAN)
    fb_dump(0);
#endif
}

static void save_idx() {
    g_prefs.putInt("idx", g_idx);
}

static void deep_sleep_now() {
    audio_mute();
    st7305_off();
    g_prefs.end();
    gpio_sleep_set_direction((gpio_num_t)PIN_KEY_UP, GPIO_MODE_INPUT);
    gpio_sleep_set_direction((gpio_num_t)PIN_KEY_MENU, GPIO_MODE_INPUT);
    gpio_sleep_set_pull_mode((gpio_num_t)PIN_KEY_UP, GPIO_PULLUP_ONLY);
    gpio_sleep_set_pull_mode((gpio_num_t)PIN_KEY_MENU, GPIO_PULLUP_ONLY);
    esp_deep_sleep_enable_gpio_wakeup((1ULL << PIN_KEY_UP) | (1ULL << PIN_KEY_MENU), ESP_GPIO_WAKEUP_GPIO_LOW);
    esp_deep_sleep_start();
}

// ---------- 按键 ----------
struct Key { int pin; bool down; bool raw; uint32_t t0; uint32_t t_change; };
static Key g_keys[3] = {{PIN_KEY_UP, false, false, 0, 0}, {PIN_KEY_MENU, false, false, 0, 0}, {PIN_KEY_DOWN, false, false, 0, 0}};


#ifdef AUDIO_TEST
void setup() {
    g_idx = 0;
    db_open(); pack_open(); audio_init();
    pinMode(PIN_AMP_EN, OUTPUT); digitalWrite(PIN_AMP_EN, LOW);
    pinMode(PIN_KEY_UP, INPUT_PULLUP);
    const int pr[4] = {10, 10, 5, 5};
    const int sh[4] = {8, 10, 8, 10};
    while (1) {
        for (int k = 0; k < 4; k++) {
            audio_beep(k + 1);                 // 第几组就嘀几声
            delay(400);
            audio_set(pr[k], sh[k]);
            audio_play(g_idx);
            delay(1200);
        }
        delay(1500);
    }
}
void loop() {}
#else
void setup() {
    gpio_deep_sleep_hold_dis();
    pinMode(PIN_AMP_EN, OUTPUT); digitalWrite(PIN_AMP_EN, LOW);
    pinMode(PIN_AUD, OUTPUT); digitalWrite(PIN_AUD, LOW);
    pinMode(PIN_KEY_UP, INPUT_PULLUP);
    pinMode(PIN_KEY_MENU, INPUT_PULLUP);
    pinMode(PIN_KEY_DOWN, INPUT_PULLUP);
    #ifdef WC_DEBUG
    Serial.begin(115200);
    #endif

#ifdef WC_DEBUG
    g_idx = 0;                     // 调试版不写 NVS：USB-JTAG 的 SOF 钩子会在 flash 写时崩
#else
    g_prefs.begin("wc", false);
    g_idx = g_prefs.getInt("idx", 0);
#endif
    diag_boot();
    diag_stage(10);

    bool ok_db = db_open();
    diag_stage(11);
    bool ok_pk = pack_open();
    diag_stage(12);
    bool ok_aud = audio_init();
    diag_stage(13);
    if (!ok_db || !ok_pk || !ok_aud) {
        if (!ok_db) diag_stage(30);
        if (!ok_pk) diag_stage(31);
        if (!ok_aud) diag_stage(32);
        #ifdef WC_DEBUG
        Serial.printf("init: db=%d pack=%d audio=%d\n", ok_db, ok_pk, ok_aud);
        #endif
        if (!ok_db) { st7305_on(); st7305_clear(false); st7305_text(6, 20, "NO DB", 2, true); st7305_flush(); st7305_off(); }
        while (1) delay(1000);
    }
    #ifdef WC_DEBUG
    if (db_crc() != pack_crc()) Serial.printf("警告: 词库 CRC %08x 和读音包 %08x 不一致\n", db_crc(), pack_crc());
    #endif
    if (g_idx >= db_count()) g_idx = 0;

    st7305_on();
    diag_stage(14);
    st7305_set_invert(false);
    draw_page();
    diag_stage(15);
#ifdef WC_FB_SCAN
    {
        const int words[4] = {0, 500, 1500, 3000};
        for (int i = 0; i < 4; i++) {
            g_idx = words[i] < db_count() ? words[i] : 0;
            draw_page();
            fb_dump(i);
        }
    }
#endif

#ifdef WC_AUDIO_SCAN
    {
        int wb = 0, fb = 0;
        int words = audio_scan(&wb, &fb);
        diag_report((uint32_t)words, ((uint32_t)wb << 16) | (uint32_t)fb);
        diag_stage(50);       // 50 = 全词解码扫描完成
    }
#endif

#ifdef WC_SELFTEST
    // 自检：翻一次 + 连播两个词，把阶段和次数写进诊断块，读分区就能确认整条链路
    {
        g_idx = 0;
        draw_page();
        audio_play(g_idx);                       // 词 0
        g_idx = 1;
        save_idx();                              // 走 NVS + 音频锁
        draw_page();
        audio_play(g_idx);                       // 词 1
        diag_stage(9);                           // 9 = 自检跑完
    }
#endif
    #ifdef WC_DEBUG
    Serial.printf("MVP 就绪：%d 词，从第 %d 开始\n", db_count(), g_idx + 1);
    #endif
}

#ifdef WC_DEBUG
static void ui_dump() {
    Serial.println("---- screen ----");
    for (int y = 0; y < view_h(); y += 4) {
        char line[80];
        int n = 0;
        for (int x = 0; x < view_w() && n < 78; x += 4) {
            int c = 0;
            for (int dy = 0; dy < 4; dy++)
                for (int dx = 0; dx < 4; dx++) {
                    int px, py;
                    map_xy(x + dx, y + dy, &px, &py);
                    c += st7305_get(px, py) ? 1 : 0;
                }
            line[n++] = c >= 6 ? '#' : (c >= 2 ? '+' : '.');
        }
        line[n] = 0;
        Serial.println(line);
    }
    const char *w, *ph, *cn;
    if (db_get(g_idx, &w, &ph, &cn)) Serial.printf("word[%d] %s | %s | %s\n", g_idx, w, ph, cn);
}
static void debug_cmd() {
    while (Serial.available()) {
        int c = Serial.read();
        if (c == 'n') { g_idx = (g_idx + 1) % db_count(); save_idx(); draw_page(); ui_dump(); }
        else if (c == 'p') { g_idx = (g_idx + db_count() - 1) % db_count(); save_idx(); draw_page(); ui_dump(); }
        else if (c == 's') { Serial.println("play..."); audio_play(g_idx); Serial.println("done"); }
        else if (c == 'd') { ui_dump(); }
    }
}
#endif

void loop() {
#ifdef WC_DEBUG
    debug_cmd();
#endif
    static uint32_t last_key = millis();
    if (millis() - last_key > 60000) deep_sleep_now();   // 60 秒没按键就睡

    for (auto &k : g_keys) {
        bool raw = digitalRead(k.pin) == LOW;
        if (raw != k.raw) { k.raw = raw; k.t_change = millis(); }
        if (millis() - k.t_change < 20) continue;   // 消抖 20ms
        bool d = k.raw;
        if (d != k.down) {
            k.down = d;
            if (d) {
                k.t0 = millis();
                last_key = millis();
            } else {
                uint32_t dur = millis() - k.t0;
                last_key = millis();
                bool longp = dur >= 700;
                diag_stage((uint8_t)(60 + (k.pin == PIN_KEY_UP ? 0 : k.pin == PIN_KEY_MENU ? 1 : 2)));
                if (k.pin == PIN_KEY_UP) {
                    if (longp) { audio_play(g_idx); }
                    else { g_idx = (g_idx + db_count() - 1) % db_count(); save_idx(); draw_page(); }
                } else if (k.pin == PIN_KEY_DOWN) {
                    if (longp) { audio_play(g_idx); }
                    else { g_idx = (g_idx + 1) % db_count(); save_idx(); draw_page(); }
                } else {
                    if (longp) { deep_sleep_now(); }
                    else { audio_play(g_idx); }
                }
            }
        }
    }
    delay(8);
}
#endif
