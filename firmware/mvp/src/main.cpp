// 单词机 MVP 固件：CET4 词库 + 读音，三键翻词，深睡
#include <Arduino.h>
#include <Preferences.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_partition.h>
#include <driver/gpio.h>
#include <string.h>

#include "board.h"
#include "db.h"
#include "audio.h"
#include "diag.h"
#include "st7305.h"
#include "font12l.h"
#include "font_examples.h"
#include "font_inter24.h"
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
template <typename G>
static const G *glyph_find(const G *g, int n, uint16_t cp) {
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
template <typename G>
static int text_w(const char *s, const G *g, int n) {
    int w = 0;
    while (*s) {
        int cp = u8_next(s);
        const G *gl = glyph_find(g, n, (uint16_t)cp);
        w += gl ? gl->w + 1 : 6;
    }
    return w;
}
template <typename G>
static void text_draw(int x, int ybase, const char *s, const G *g, int n, const uint8_t *bits, bool black) {
    while (*s) {
        int cp = u8_next(s);
        const G *gl = glyph_find(g, n, (uint16_t)cp);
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
enum class Page { Word, Examples, Settings, Books };
static Page g_page = Page::Word;
static bool g_autoplay = true;
static bool g_auto_sleep = false;        // 自动深睡：默认关，免得屏幕黑掉看着像死机
static int g_book_cursor = 0;
static int g_want_book = -1;
static int g_vol_shift = 8;              // 8 = 0dB（默认最大声）；9/10/11 = -6/-12/-18dB
static constexpr int kCarrierPrescale = 5;   // 80MHz/5 = 16MHz 载波，噪声更低
static bool g_examples_ready = false;
static char g_example[2048];
static int g_example_page = 0;
static int g_example_pages = 1;

static void draw_body(int y, const char *text) {
    text_draw(6, y, text, font_examples_glyphs, font_examples_count, font_examples_bits, true);
}

static void draw_rule(int y) {
    for (int x = 6; x < view_w() - 6; ++x) lpix(x, y, true);
}

static void draw_footer(const char *hint, const char *count) {
    const int baseline = view_h() - 4;
    draw_rule(baseline - 13);
    draw_body(baseline, hint);
    const int width = text_w(count, font_examples_glyphs, font_examples_count);
    text_draw(view_w() - 6 - width, baseline, count, font_examples_glyphs,
              font_examples_count, font_examples_bits, true);
}

static void draw_examples(const char *word) {
    constexpr int rows = 5;
    text_draw(6, 23, word, font20_glyphs, font20_count, font20_bits, true);
    draw_rule(28);
    if (!*g_example) draw_body(48, g_examples_ready ? "无例句" : "未安装例句包");
    int row = 0;
    const char *p = g_example;
    while (*p) {
        const char *start = p, *space = nullptr;
        int width = 0;
        while (*p && *p != '\n') {
            const char *next = p;
            const int cp = u8_next(next);
            const auto *glyph = glyph_find(font_examples_glyphs, font_examples_count, (uint16_t)cp);
            const int advance = glyph ? glyph->w + 1 : 6;
            if (p != start && width + advance > view_w() - 12) break;
            width += advance;
            if (cp == ' ') space = p;
            p = next;
        }
        if (*p && *p != '\n' && *p != ' ' && space && space > start) p = space;
        if (row / rows == g_example_page) {
            char line[256];  // 250 px 下，每行 UTF-8 字节数低于此限
            const size_t n = p - start;
            if (n < sizeof line) {
                memcpy(line, start, n);
                line[n] = 0;
                draw_body(43 + 14 * (row % rows), line);
            }
        }
        ++row;
        while (*p == ' ') ++p;
        if (*p == '\n') ++p;
    }
    g_example_pages = row ? (row + rows - 1) / rows : 1;
    char foot[32];
    if (g_example_pages > 1) {
        snprintf(foot, sizeof foot, "%s%d / %d%s", g_example_page > 0 ? "< " : "",
                 g_example_page + 1, g_example_pages, g_example_page + 1 < g_example_pages ? " >" : "");
    } else {
        snprintf(foot, sizeof foot, "%s", row ? "1 / 1" : "");
    }
    draw_footer("菜单: 返回", foot);
}

#if defined(WC_FB_DUMP) || defined(WC_FB_SCAN)
// 把帧缓存写进 progress 分区第 slot 槽（偏移 4096 + slot*8192），电脑端读出来解码
static void fb_dump(int slot) {
    int len = 0;
    const uint8_t *fb = st7305_fb(&len);
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x42, "progress");
    if (!p || !fb) return;
    uint32_t off = 4096 + slot * 8192;
    if (len <= 0 || len > 8192 || off + 8192 > p->size) return;
    if (esp_partition_erase_range(p, off, 8192) != ESP_OK ||
        esp_partition_write(p, off, fb, len) != ESP_OK) diag_stage(DIAG_FB_ERROR);
}
#endif

#ifdef WC_DBG_REPORT
// 把几个数写进 coredump 分区（64KB，平时不用），电脑端读 0xDF0000 就能看到
static void dbg_report4(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x03, "coredump");
    if (!p) return;
    uint32_t v[4] = {a, b, c, d};
    esp_partition_erase_range(p, 0, 4096);
    esp_partition_write(p, 0, v, sizeof v);
}
#endif

static void draw_books() {
    draw_body(20, "选书");
    for (int k = 0; k < 3; k++) {
        int i = g_book_cursor - 1 + k;
        if (i < 0 || i >= books_count()) continue;
        char line[40];
        snprintf(line, sizeof line, "%s%s %d", i == g_book_cursor ? ">" : " ", book_name(i), book_words(i));
        draw_body(44 + k * 24, line);
    }
    draw_body(112, "上下选 菜单确定");
}


// ---------- 电量 ----------
static int battery_mv() {
    int sum = 0;
    for (int i = 0; i < 8; i++) sum += analogReadMilliVolts(PIN_VBAT);
    return (sum / 8) * 2;                    // 1M/1M 分压
}

static int battery_percent(int mv) {
    if (mv >= 4150) return 100;
    if (mv <= 3400) return 0;
    if (mv >= 3800) return 60 + (mv - 3800) * 40 / 350;
    return (mv - 3400) * 60 / 400;
}

static void draw_battery() {
    const int pct = battery_percent(battery_mv());
    const int iw = 16, ih = 9;
    const int ix = view_w() - 6 - iw - 3, iy = 5;
    for (int x = 0; x < iw; x++) { lpix(ix + x, iy, true); lpix(ix + x, iy + ih - 1, true); }
    for (int y = 0; y < ih; y++) { lpix(ix, iy + y, true); lpix(ix + iw - 1, iy + y, true); }
    for (int y = 2; y < ih - 2; y++) lpix(ix + iw, iy + y, true);
    const int fill = (iw - 4) * pct / 100;
    for (int x = 0; x < fill; x++) for (int y = 2; y < ih - 2; y++) lpix(ix + 2 + x, iy + y, true);
    char txt[8];
    snprintf(txt, sizeof txt, "%d", pct);      // 不显示百分号，避免挤到电池图标
    text_draw(ix - 7 - 22, iy + 8, txt, font_examples_glyphs, font_examples_count, font_examples_bits, true);
}

static void draw_page() {
    const char *w = "", *ph = "", *cn = "";
    if (!db_get(g_idx, &w, &ph, &cn)) return;
    st7305_clear(false);
    if (g_page == Page::Books) {
        draw_books();
    } else if (g_page == Page::Examples) {
        draw_examples(w);
    } else if (g_page == Page::Settings) {
        draw_body(20, "设置");
        draw_body(45, g_autoplay ? "自动读音：开" : "自动读音：关");
        char vol[32];
        if (g_vol_shift == 8) snprintf(vol, sizeof vol, "音量：0 dB（最大）");
        else snprintf(vol, sizeof vol, "音量：-%d dB", (g_vol_shift - 8) * 6);
        draw_body(62, vol);
        draw_body(84, g_auto_sleep ? "自动深睡：开" : "自动深睡：关");
        draw_body(106, "上:读音 下:音量 长按菜单:深睡");
    } else {

    text_draw(6, 26, w, font20_glyphs, font20_count, font20_bits, true);   // 20px 统一字体：英文和日文都能显示
    if (ph && *ph) text_draw(6, 42, ph, font12l_glyphs, font12l_count, font12l_bits, true);
    draw_rule(47);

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
            const auto *gl = glyph_find(font_examples_glyphs, font_examples_count, (uint16_t)cp);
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
        draw_body(y, buf);
        y += 16;
        line++;
        if (*p == '\n') p++;
        while (*p == ' ') p++;
    }

    // 页脚：序号 / 总数
    char foot[32];
    snprintf(foot, sizeof foot, "%d / %d", g_idx + 1, db_count());
    draw_footer(g_examples_ready ? "菜单: 例句" : "", foot);
    }
    draw_battery();
    st7305_flush();
#if defined(WC_FB_DUMP) || defined(WC_FB_SCAN)
    fb_dump(0);
#endif
}

static void save_idx() {
    g_prefs.putInt("idx", g_idx);
}

static void handle_key(int pin, bool longp) {
    if (g_page == Page::Books) {
        if (pin == PIN_KEY_MENU) {
            book_select(g_book_cursor);
            g_idx = 0;
#ifndef WC_DEBUG
            g_prefs.putInt("book", g_book_cursor);
            g_prefs.putInt("idx", 0);
#endif
            g_page = Page::Word;
        } else if (!longp) {
            g_book_cursor += (pin == PIN_KEY_UP ? -1 : 1);
            if (g_book_cursor < 0) g_book_cursor = books_count() - 1;
            if (g_book_cursor >= books_count()) g_book_cursor = 0;
        }
        draw_page();
        return;
    }
    if (pin == PIN_KEY_UP && longp) {          // 长按上：选书
        g_book_cursor = book_current();
        g_page = Page::Books;
        draw_page();
        return;
    }
    if (pin == PIN_KEY_MENU) {
        if (g_page == Page::Settings) {
            g_page = Page::Word;
        } else if (longp) {
            g_page = Page::Settings;
        } else if (g_page == Page::Examples) {
            g_page = Page::Word;
        } else {
            examples_get(g_idx, g_example, sizeof g_example);
            g_example_page = 0;
            g_page = Page::Examples;
        }
        draw_page();
        return;
    }
    if (g_page == Page::Settings) {
        if (longp) {
            g_auto_sleep = !g_auto_sleep;
#ifndef WC_DEBUG
            g_prefs.putBool("sleep", g_auto_sleep);
#endif
            draw_page();
            return;
        }
        if (!longp) {
            if (pin == PIN_KEY_UP) {
                g_autoplay = !g_autoplay;
#ifndef WC_DEBUG
                g_prefs.putBool("autoplay", g_autoplay);
#endif
            } else {
                g_vol_shift = g_vol_shift >= 11 ? 8 : g_vol_shift + 1;   // 0 / -6 / -12 / -18 dB
                audio_set(kCarrierPrescale, g_vol_shift);
#ifndef WC_DEBUG
                g_prefs.putInt("vol", g_vol_shift);
#endif
            }
            draw_page();
        }
    } else if (longp) {
        audio_play(g_idx);
    } else if (g_page == Page::Examples) {
        const int next = g_example_page + (pin == PIN_KEY_UP ? -1 : 1);
        if (next >= 0 && next < g_example_pages) {
            g_example_page = next;
            draw_page();
        }
    } else {
        g_idx = (g_idx + db_count() + (pin == PIN_KEY_UP ? -1 : 1)) % db_count();
        save_idx();
        draw_page();
        if (g_autoplay) audio_play(g_idx);
    }
}

static void deep_sleep_now() {
    static bool wake_config_failed = false;
    if (wake_config_failed) return;
    // 低电平触发：先等两个唤醒键松开，避免一入睡就被按住的键唤醒。
    if (digitalRead(PIN_KEY_UP) == LOW || digitalRead(PIN_KEY_MENU) == LOW) return;
    constexpr uint64_t wake_mask = (1ULL << PIN_KEY_UP) | (1ULL << PIN_KEY_MENU);
    if (gpio_set_pull_mode((gpio_num_t)PIN_KEY_UP, GPIO_PULLUP_ONLY) != ESP_OK ||
        gpio_set_pull_mode((gpio_num_t)PIN_KEY_MENU, GPIO_PULLUP_ONLY) != ESP_OK ||
        esp_deep_sleep_enable_gpio_wakeup(wake_mask, ESP_GPIO_WAKEUP_GPIO_LOW) != ESP_OK) {
        diag_stage(DIAG_WAKE_CONFIG_ERROR);
        wake_config_failed = true;  // 本次运行不再尝试入睡，设备仍可使用
        return;
    }
    diag_stage(DIAG_SLEEP);
    audio_mute();
    st7305_off();
    g_prefs.end();
    esp_deep_sleep_start();
}

// ---------- 按键 ----------
struct Key {
    explicit Key(int gpio) : pin(gpio) {}
    int pin;
    bool down = false, raw = false, suppress_release = false;
    uint32_t t0 = 0, t_change = 0;
};
static Key g_keys[] = {Key(PIN_KEY_UP), Key(PIN_KEY_MENU), Key(PIN_KEY_DOWN)};
static constexpr uint32_t IDLE_SLEEP_MS = 60000;

static void init_keys() {
    const bool gpio_wake = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO;
    const uint64_t wake_pins = gpio_wake ? esp_sleep_get_gpio_wakeup_status() : 0;
    for (auto &k : g_keys) {
        pinMode(k.pin, INPUT_PULLUP);
        k.raw = k.down = digitalRead(k.pin) == LOW;
        k.suppress_release = k.down || ((wake_pins >> k.pin) & 1);
        k.t0 = millis();
        k.t_change = millis();
    }
}


#ifdef AUDIO_TEST
void setup() {
    g_idx = 0;
    db_open(); audio_init();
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
#ifdef WC_DB_ONLY
    {
        bool ok = db_open();
        int sel = 0;
        for (int i = 0; i < books_count(); i++) if (!strcmp(book_tag(i), "ox3000")) { sel = book_select(i) ? 1 : 0; break; }
        const uint32_t pc = (uint32_t)pack_count();
        const uint32_t selres = (uint32_t)sel;
        const uint32_t pf = (uint32_t)pack_frames(0);
        bool aud = audio_init();
        const uint32_t t0 = millis();
        bool played = aud && audio_play(0);
        const uint32_t dt = millis() - t0;
        dbg_report4(pc, pf, dt, (aud ? 2u : 0u) | (played ? 1u : 0u));
        while (1) delay(1000);
    }
#endif
    gpio_deep_sleep_hold_dis();
    analogSetPinAttenuation(PIN_VBAT, ADC_11db);
    pinMode(PIN_AMP_EN, OUTPUT); digitalWrite(PIN_AMP_EN, LOW);
    pinMode(PIN_AUD, OUTPUT); digitalWrite(PIN_AUD, LOW);
    init_keys();
    #ifdef WC_DEBUG
    Serial.begin(115200);
    #endif

#ifdef WC_DEBUG
    g_idx = 0;                     // 调试版不写 NVS：USB-JTAG 的 SOF 钩子会在 flash 写时崩
#else
    g_prefs.begin("wc", false);
    g_idx = g_prefs.getInt("idx", 0);
    g_autoplay = g_prefs.getBool("autoplay", true);
    g_auto_sleep = g_prefs.getBool("sleep", false);
    g_vol_shift = g_prefs.getInt("vol", 8);
    { int b = g_prefs.getInt("book", -1); if (b >= 0) g_want_book = b; }
#endif
    diag_boot();
    diag_stage(10);
#ifdef WC_KEYPROBE
    diag_report(digitalRead(PIN_KEY_UP) == LOW ? 1 : 0,
                (digitalRead(PIN_KEY_MENU) == LOW ? 1 : 0) | (digitalRead(PIN_KEY_DOWN) == LOW ? 2 : 0));
#endif

    bool ok_db = db_open();
    if (ok_db && g_want_book >= 0 && g_want_book < books_count()) book_select(g_want_book);
    g_examples_ready = ok_db && examples_open();
    diag_stage(11);
    bool ok_pk = pack_ready();
    diag_stage(12);
    bool ok_aud = true;
#ifndef WC_NO_AUDIO
    ok_aud = audio_init();
#endif
    diag_report((ok_db ? 1u : 0u) | (ok_pk ? 2u : 0u) | (ok_aud ? 4u : 0u), (uint32_t)db_count());   // init 状态：bit0 db bit1 pack bit2 audio
    diag_stage(13);
    if (ok_aud) audio_set(kCarrierPrescale, g_vol_shift);
    if (!ok_db || !ok_aud) {          // 读音包是可选的：这本书没读音就静音，不能挡住使用
        if (!ok_db) diag_stage(30);
        if (!ok_pk) diag_stage(31);   // 只记录，不拦
        if (!ok_aud) diag_stage(32);
        #ifdef WC_DEBUG
        Serial.printf("init: db=%d pack=%d audio=%d\n", ok_db, ok_pk, ok_aud);
        #endif
        if (!ok_db) { st7305_on(); st7305_clear(false); st7305_text(6, 20, "NO DB", 2, true); st7305_flush(); st7305_off(); }
        while (1) delay(1000);
    }
    #ifdef WC_DEBUG
    if (pack_ready() && pack_count() != db_count()) Serial.printf("警告: 本书 %d 词，读音包 %d 词\n", db_count(), pack_count());
    #endif
    if (g_idx >= db_count()) g_idx = 0;

#ifdef WC_MB_SELFTEST
    {
        // 多书自检：结果打包进 diag_report(位掩码, 包词数)，下次开机能从 WCD2 记录里读出来
        uint32_t mask = 0;
        if (books_count() > 0) mask |= 1u << 0;
        int ok = 0;
        for (int i = 0; i < books_count(); i++) {
            if (!strcmp(book_tag(i), "ox3000")) { ok = book_select(i) ? 1 : -1; break; }
        }
        if (ok > 0) mask |= 1u << 1;
        const char *a = "", *b = "", *c = "";
        if (db_get(0, &a, &b, &c)) mask |= 1u << 2;
        if (pack_ready()) mask |= 1u << 3;
        if (ok > 0 && audio_play(0)) mask |= 1u << 4;
        diag_report(mask, (uint32_t)pack_count());
        g_idx = 0;
        book_select(0);
    }
#endif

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
        // 自检前先切到有读音的书
        for (int i = 0; i < books_count(); i++) {
            if (!strcmp(book_tag(i), "ox3000")) { book_select(i); break; }
        }
#ifdef WC_DBG_REPORT
        {
            int nb = books_count();
            int sel = 0;
            for (int i = 0; i < nb; i++) if (!strcmp(book_tag(i), "ox3000")) { sel = book_select(i) ? 1 : -1; break; }
            dbg_report4((uint32_t)nb, (uint32_t)(sel & 0xFF), (uint32_t)book_words(9), (uint32_t)pack_count());
        }
#endif
        g_idx = 0;
        draw_page();
        const bool first = audio_play(g_idx);
#ifdef WC_DBG_REPORT
        dbg_report4((uint32_t)pack_count(), (uint32_t)audio_dbg(0), (uint32_t)audio_dbg(1), (uint32_t)((audio_dbg(2) & 0xFFFF) | ((audio_dbg(3) & 0xFF) << 16) | (first ? 0x80000000u : 0)));
#endif
        g_idx = 1;
        save_idx();
        draw_page();
        const bool second = audio_play(g_idx);
        diag_stage(9);
        diag_selftest(first, second);
    }
#endif
    #ifdef WC_DEBUG
    Serial.printf("MVP 就绪：%d 词，从第 %d 开始\n", db_count(), g_idx + 1);
    #endif
#if !defined(WC_FB_SCAN) && !defined(WC_AUDIO_SCAN) && !defined(WC_SELFTEST)
    // 冷启动时读当前词；唤醒、崩溃重启保持安静，避免重启后再次触发播放故障。
    if (g_autoplay && esp_reset_reason() == ESP_RST_POWERON) audio_play(g_idx);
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

    for (auto &k : g_keys) {
        bool raw = digitalRead(k.pin) == LOW;
        if (raw != k.raw) { k.raw = raw; k.t_change = millis(); }
        if (millis() - k.t_change < 20) continue;   // 消抖 20ms
        bool d = k.raw;
        if (!d && !k.down) k.suppress_release = false;
        if (d != k.down) {
            k.down = d;
            if (d) {
                k.t0 = millis();
                last_key = millis();
            } else {
                uint32_t dur = millis() - k.t0;
                last_key = millis();
                if (k.suppress_release) { k.suppress_release = false; continue; }
                bool longp = dur >= 700;
                diag_key((uint8_t)(60 + (k.pin == PIN_KEY_UP ? 0 : k.pin == PIN_KEY_MENU ? 1 : 2)));
                handle_key(k.pin, longp);
            }
        }
    }
    const uint32_t now = millis();
    if (g_auto_sleep && now - last_key >= IDLE_SLEEP_MS) {
        bool ready = true;
        for (const auto &k : g_keys) {
            if (k.raw || k.down || now - k.t_change < 20) ready = false;
        }
        if (ready) deep_sleep_now();
    }
    delay(8);
}
#endif
