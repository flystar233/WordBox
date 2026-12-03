// 单词机 MVP 固件：多词书学习 + 详解 + 读音 + 自动深睡
#include <Arduino.h>
#include <Preferences.h>
#include <esp_sleep.h>
#include <esp_system.h>
#include <esp_partition.h>
#include <driver/gpio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "db.h"
#include "study.h"
#include "audio.h"
#include "diag.h"
#include "st7305.h"
#include "font12l.h"
#include "font_examples.h"
#include "font20.h"
#include "font26.h"
#include "font32.h"
#include "font40.h"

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
static const G *glyph_find(const G *g, int n, int cp) {
    if (cp < 0 || cp > 0xFFFF) return nullptr;
    const uint16_t target = static_cast<uint16_t>(cp);
    int lo = 0, hi = n - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2;
        if (g[mid].cp == target) return &g[mid];
        if (g[mid].cp < target) lo = mid + 1; else hi = mid - 1;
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
        const int cp = u8_next(s);
        const G *gl = glyph_find(g, n, cp);
        w += gl ? gl->w + 1 : 6;
    }
    return w;
}
template <typename G>
static void text_draw(int x, int ybase, const char *s, const G *g, int n, const uint8_t *bits, bool black) {
    while (*s) {
        const int cp = u8_next(s);
        const G *gl = glyph_find(g, n, cp);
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

// ---------- 词库与学习状态 ----------
static Preferences g_prefs;
enum class Page { Study, Examples, Settings, Books };
static Page g_page = Page::Study;
static bool g_study_ready = false, g_revealed = false, g_study_error = false;
static bool g_first_book = false;
static constexpr uint32_t IDLE_SLEEP_MINUTES = 10;
static constexpr uint32_t IDLE_SLEEP_MS = IDLE_SLEEP_MINUTES * 60000u;
static bool g_autoplay = false;
static bool g_audio_ready = false;
static bool g_book_error = false;
static int g_book_cursor = 0;
static int g_want_book = -1;
static int g_vol_shift = 8;                  // 8 = 0dB（默认最大声）；9/10/11 = -6/-12/-18dB
static constexpr int kCarrierPrescale = 5;   // 80MHz/5 = 16MHz 载波，噪声更低
static bool g_examples_ready = false;
static char g_example[2048];
static int g_example_page = 0;
static int g_example_pages = 1;
#if defined(WC_DEBUG) || defined(WC_FB_SCAN) || defined(WC_SELFTEST)
static int g_test_idx = 0;
#endif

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

template <typename G>
static int glyph_text_right(const char *word, const G *glyphs, int count) {
    int x = 0, right = 0;
    while (*word) {
        const auto *g = glyph_find(glyphs, count, u8_next(word));
        if (g) {
            const int ink = x + g->xoff + g->w;
            if (ink > right) right = ink;
            x += g->w + 1;
        } else {
            x += 6;
        }
    }
    return right > x ? right : x;
}

template <typename G>
static void truncate_label(const char *word, int maxw, const G *glyphs, int count, char *out, size_t cap) {
    if (cap < 4) { if (cap) out[0] = 0; return; }
    memcpy(out, "...", 4);
    const char *p = word;
    while (*p) {
        const char *next = p;
        u8_next(next);
        const size_t bytes = static_cast<size_t>(next - word);
        if (bytes + 4 > cap) break;
        memcpy(out, word, bytes);
        memcpy(out + bytes, "...", 4);
        if (glyph_text_right(out, glyphs, count) > maxw) {
            memcpy(out + (p - word), "...", 4);
            break;
        }
        p = next;
    }
}

static void draw_examples(const char *word) {
    constexpr int rows = 5;
    // 顶部左侧留给标题，右侧为电量图标与数字预留 58 px，避免重叠。
    const int title_maxw = view_w() - 64;
    if (glyph_text_right(word, font20_glyphs, font20_count) <= title_maxw) {
        text_draw(6, 23, word, font20_glyphs, font20_count, font20_bits, true);
    } else if (glyph_text_right(word, font_examples_glyphs, font_examples_count) <= title_maxw) {
        draw_body(19, word);
    } else {
        char label[132];
        truncate_label(word, title_maxw, font_examples_glyphs, font_examples_count, label, sizeof label);
        draw_body(19, label);
    }
    draw_rule(28);
    if (!*g_example) draw_body(48, g_examples_ready ? "无详解" : "未安装详解包");
    int row = 0;
    const char *p = g_example;
    while (*p) {
        const char *start = p, *space = nullptr;
        int width = 0;
        while (*p && *p != '\n') {
            const char *next = p;
            const int cp = u8_next(next);
            const auto *glyph = glyph_find(font_examples_glyphs, font_examples_count, cp);
            const int advance = glyph ? glyph->w + 1 : 6;
            if (p != start && width + advance > view_w() - 12) break;
            width += advance;
            if (cp == ' ') space = p;
            p = next;
        }
        if (*p && *p != '\n' && *p != ' ' && space && space > start) p = space;
        if (row / rows == g_example_page) {
            char line[256];  // 250 px 下，每行 UTF-8 字节数低于此限
            const size_t n = static_cast<size_t>(p - start);
            if (n < sizeof line) {
                memcpy(line, start, n);
                line[n] = 0;
                draw_body(43 + 14 * (row % rows), line);
            }
        }
        ++row;
        while (*p == ' ') ++p;
        if (*p == '\n') {
            ++p;
            if (*p == '\n') {
                // 空行分隔释义、例句和义项。下一段另起一页，长段仍可续页。
                while (*p == '\n') ++p;
                if (*p) row = ((row + rows - 1) / rows) * rows;
            }
        }
    }
    g_example_pages = row ? (row + rows - 1) / rows : 1;
    char foot[32];
    if (g_example_pages > 1) {
        snprintf(foot, sizeof foot, "%s%d / %d%s", g_example_page > 0 ? "< " : "",
                 g_example_page + 1, g_example_pages, g_example_page + 1 < g_example_pages ? " >" : "");
    } else {
        snprintf(foot, sizeof foot, "%s", row ? "1 / 1" : "");
    }
    draw_footer("中键: 返回", foot);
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
// 把调试数值写进 coredump 分区，电脑端可按分区表地址读取
static void dbg_report4(uint32_t a, uint32_t b, uint32_t c, uint32_t d) {
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x03, "coredump");
    if (!p) return;
    uint32_t v[4] = {a, b, c, d};
    esp_partition_erase_range(p, 0, 4096);
    esp_partition_write(p, 0, v, sizeof v);
}
#endif

static void panel_text(int x, int y, const char *text, bool black = true) {
    text_draw(x, y, text, font_examples_glyphs, font_examples_count, font_examples_bits, black);
}

static void panel_right(int right, int y, const char *text, bool black = true) {
    panel_text(right - text_w(text, font_examples_glyphs, font_examples_count), y, text, black);
}

static void panel_fill(int x, int y, int w, int h) {
    for (int row = y; row < y + h; ++row)
        for (int col = x; col < x + w; ++col) lpix(col, row, true);
}

static void draw_books() {
    draw_body(15, g_first_book ? "请选择一本词书" : "词书");
    draw_rule(22);
    const int count = books_count();
    constexpr int rows = 4, row_h = 18;
    const int last_start = count > rows ? count - rows : 0;
    int first = g_book_cursor > 0 ? g_book_cursor - 1 : 0;
    if (first > last_start) first = last_start;
    for (int row = 0; row < rows && first + row < count; ++row) {
        const int i = first + row, y = 25 + row * row_h;
        const bool selected = i == g_book_cursor;
        if (selected) panel_fill(6, y, view_w() - 12, row_h - 1);
        panel_text(12, y + 13, book_name(i), !selected);
        if (!g_first_book && i == book_current()) panel_text(126, y + 13, "当前", !selected);
        char words[24];
        snprintf(words, sizeof words, "%d 词", book_words(i));
        panel_right(view_w() - 12, y + 13, words, !selected);
    }
    char position[24];
    snprintf(position, sizeof position, "%d / %d", g_book_cursor + 1, count);
    const char *hint = g_first_book
        ? (g_book_error ? "无法开始学习，请重试" : "上下:选择 中键:开始")
        : (g_book_error ? "无法打开词书" : "上下:选择 中键:确认 长按:返回");
    draw_footer(hint, position);
}

static void draw_settings() {
    draw_body(15, "设置");
    draw_rule(22);
    draw_body(43, "单词读音");
    panel_right(view_w() - 12, 43, !g_audio_ready ? "不可用" : g_autoplay ? "开" : "关");
    draw_rule(51);
    draw_body(69, "音量");
    char volume[16];
    snprintf(volume, sizeof volume, "%d dB", (8 - g_vol_shift) * 6);
    panel_right(view_w() - 12, 69, g_audio_ready ? volume : "--");
    draw_rule(77);
    draw_body(95, "深睡");
    char sleep_hint[32];
    snprintf(sleep_hint, sizeof sleep_hint, "%u 分钟无操作", static_cast<unsigned>(IDLE_SLEEP_MINUTES));
    panel_right(view_w() - 12, 95, sleep_hint);
    draw_footer("上:读音 下:音量", "中键:返回");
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

static constexpr uint32_t BATTERY_REFRESH_MS = 15000;
static uint32_t g_battery_sample_ms = 0;
static int g_battery_mv = -1;
static int g_battery_pct = -1;

static bool refresh_battery() {
    const uint32_t now = millis();
    if (g_battery_pct >= 0 && now - g_battery_sample_ms < BATTERY_REFRESH_MS) return false;
    g_battery_sample_ms = now;
    const int mv = battery_mv();
    if (g_battery_mv < 0) {
        g_battery_mv = mv;
        g_battery_pct = battery_percent(mv);
        return false;
    }
    // 1M/1M 高阻分压 ADC 易抖动，先平滑再按 2% 迟滞决定是否整屏重绘。
    g_battery_mv = (g_battery_mv * 3 + mv + 2) / 4;
    const int pct = battery_percent(g_battery_mv);
    const bool boundary = (pct == 0 || pct == 100) && pct != g_battery_pct;
    if (!boundary && abs(pct - g_battery_pct) < 2) return false;
    g_battery_pct = pct;
    return true;
}

static void draw_battery() {
    refresh_battery();
    const int pct = g_battery_pct;
    const int iw = 16, ih = 9;
    const int ix = view_w() - 6 - iw - 3, iy = 5;
    for (int x = 0; x < iw; x++) { lpix(ix + x, iy, true); lpix(ix + x, iy + ih - 1, true); }
    for (int y = 0; y < ih; y++) { lpix(ix, iy + y, true); lpix(ix + iw - 1, iy + y, true); }
    for (int y = 2; y < ih - 2; y++) lpix(ix + iw, iy + y, true);
    const int fill = (iw - 4) * pct / 100;
    for (int x = 0; x < fill; x++) for (int y = 2; y < ih - 2; y++) lpix(ix + 2 + x, iy + y, true);
    char txt[8];
    snprintf(txt, sizeof txt, "%d", pct);      // 不显示百分号，避免挤到电池图标
    panel_right(ix - 5, iy + 8, txt);
}

static void draw_title(const char *word, const Glyph *glyphs, int count, const uint8_t *bits, bool centered) {
    if (!centered) {
        text_draw(10, 47, word, glyphs, count, bits, true);
        return;
    }
    int x = 0, left = view_w(), right = 0, top = view_h(), bottom = -view_h();
    for (const char *p = word; *p;) {
        const auto *g = glyph_find(glyphs, count, u8_next(p));
        if (!g) { x += 6; continue; }
        const int gx = x + g->xoff, gy = g->yoff;
        if (gx < left) left = gx;
        if (gx + g->w > right) right = gx + g->w;
        if (gy < top) top = gy;
        if (gy + g->h > bottom) bottom = gy + g->h;
        x += g->w + 1;
    }
    if (left < right) text_draw((view_w() - left - right) / 2, (view_h() - top - bottom) / 2,
                                 word, glyphs, count, bits, true);
}

static void draw_headword(const char *word, bool centered = false) {
    const int maxw = view_w() - 20;
    if (centered && glyph_text_right(word, font40_glyphs, font40_count) <= maxw) {
        draw_title(word, font40_glyphs, font40_count, font40_bits, true);
    } else if (glyph_text_right(word, font32_glyphs, font32_count) <= maxw) {
        draw_title(word, font32_glyphs, font32_count, font32_bits, centered);
    } else if (glyph_text_right(word, font26_glyphs, font26_count) <= maxw) {
        draw_title(word, font26_glyphs, font26_count, font26_bits, centered);
    } else if (glyph_text_right(word, font20_glyphs, font20_count) <= maxw) {
        draw_title(word, font20_glyphs, font20_count, font20_bits, centered);
    } else {
        char label[132];
        truncate_label(word, maxw, font20_glyphs, font20_count, label, sizeof label);
        draw_title(label, font20_glyphs, font20_count, font20_bits, centered);
    }
}

static bool study_has_card() {
    const auto &r = study::round();
    return r.book == book_current() && r.left && r.cards[0] < db_count();
}

static void draw_study_card(const char *w, const char *ph, const char *cn) {
    panel_text(10, 13, book_name(book_current()));
    const auto &r = study::round();
    const unsigned total = static_cast<unsigned>(r.left) + static_cast<unsigned>(r.passed);
    if (total && r.book == book_current()) {
        char progress[16];
        snprintf(progress, sizeof progress, "%u/%u", static_cast<unsigned>(r.passed) + 1u, total);
        panel_right(view_w() - 62, 13, progress);
    }
    if (!g_revealed) {
        draw_headword(w, true);
        draw_footer(g_study_error ? "保存失败，请重试" : "下:已熟跳过", "中键:释义");
        return;
    }
    draw_headword(w);
    if (*ph) text_draw(10, 61, ph, font12l_glyphs, font12l_count, font12l_bits, true);
    for (int x = 10; x < view_w() - 10; ++x) lpix(x, 65, true);

    // 释义沿整屏宽度排版，保留三行和独立页脚。
    int y = 78, line = 0;
    char buf[256];
    const int maxw = view_w() - 20;
    const char *p = cn;
    while (*p && line < 3) {
        const char *start = p;
        int wpx = 0;
        const char *last_break = nullptr;
        while (*p) {
            const char *q = p;
            const int cp = u8_next(q);
            if (cp == '\n') break;
            const auto *gl = glyph_find(font_examples_glyphs, font_examples_count, cp);
            const int adv = gl ? gl->w + 1 : 6;
            if (p != start && wpx + adv > maxw) break;
            wpx += adv;
            // 空格断在空格前，标点断在标点后，避免逗号/分号落到下一行行首。
            if (cp == ' ') last_break = p;
            else if (cp == ',' || cp == ';' || cp == 0xFF0C || cp == 0xFF1B) last_break = q;
            p = q;
        }
        if (*p && *p != '\n' && last_break && last_break > start) p = last_break;
        int len = (int)(p - start);
        if (len > 250) len = 250;
        memcpy(buf, start, len);
        buf[len] = 0;
        panel_text(10, y, buf);
        y += 12;
        line++;
        if (*p == '\n') p++;
        while (*p == ' ') p++;
    }
    draw_footer(g_study_error ? "保存失败，请重试" : "上:记得 下:忘了", g_examples_ready ? "中键:详解" : "");
}

static void draw_page() {
    const char *w = "", *ph = "", *cn = "";
    const auto &r = study::round();
    const bool card = study_has_card();
    int index = card ? r.cards[0] : -1;
#if defined(WC_DEBUG) || defined(WC_FB_SCAN) || defined(WC_SELFTEST)
    if (!g_study_ready) index = g_test_idx;
#endif
    const bool need_word = (g_page == Page::Examples && index >= 0) ||
                           (g_page == Page::Study && index >= 0);
    if (need_word && !db_get(index, &w, &ph, &cn)) return;
    st7305_clear(false);
    if (g_page == Page::Books) draw_books();
    else if (g_page == Page::Examples) draw_examples(w);
    else if (g_page == Page::Settings) draw_settings();
    else if (index < 0) {
        panel_text(10, 13, book_name(book_current()));
        char status[40];
        snprintf(status, sizeof status, "本轮记得 %u 词", unsigned(r.passed));
        panel_text(10, 45, r.passed && r.book == book_current() ? status : "开始学习");
        if (g_study_error) panel_text(10, 78, "保存失败，请重试");
        draw_footer("中键:下一轮", "长按上:词书");
    } else draw_study_card(w, ph, cn);
    draw_battery();
    st7305_flush();
#if defined(WC_FB_DUMP) || defined(WC_FB_SCAN)
    fb_dump(0);
#endif
}

static void maybe_play_current() {
    if (g_autoplay && g_audio_ready && study_has_card()) {
        audio_play(study::round().cards[0]);
    }
}

static void start_study_round() {
    study::Round next{};
    next.book = static_cast<uint8_t>(book_current());
    uint16_t urgent[study::capacity];     // state == 2（忘了待重练）
    uint16_t review[study::capacity];     // state == 3（上轮错词下轮巩固）
    uint16_t fresh[20];                   // state == 0（前 20 个未学词）
    uint16_t mastered[study::capacity];   // state == 1（全书掌握后的水塘抽样复习）
    unsigned n_urgent = 0, n_review = 0, n_fresh = 0, n_mastered = 0;
    uint32_t mastered_seen = 0;
    const int total = db_count();
    const unsigned dcount = dict_count();
    uint32_t ids[128];
    for (int base = 0; base < total && base <= UINT16_MAX; base += 128) {
        const int got = book_read_words(base, ids, 128);
        if (got <= 0) break;
        for (int j = 0; j < got && base + j <= UINT16_MAX; ++j) {
            const uint32_t id = ids[j];
            if (id >= dcount) continue;
            const uint16_t pos = static_cast<uint16_t>(base + j);
            const uint8_t st = study::state(id);
            if (st == 2 && n_urgent < study::capacity) urgent[n_urgent++] = pos;
            else if (st == 3 && n_review < study::capacity) review[n_review++] = pos;
            else if (st == 0 && n_fresh < 20) fresh[n_fresh++] = pos;
            else if (st == 1) {
                ++mastered_seen;
                if (n_mastered < study::capacity) {
                    mastered[n_mastered++] = pos;
                } else {
                    const uint32_t slot = esp_random() % mastered_seen;
                    if (slot < study::capacity) mastered[slot] = pos;
                }
            }
        }
    }
    // 优先复习待重练(2)与巩固词(3)，再配最多 5 个新词(0)；全书掌握时随机抽已掌握词(1)复习。
    const unsigned fresh_quota = n_fresh < 5 ? n_fresh : 5;
    const unsigned review_quota = study::capacity - fresh_quota;
    for (unsigned i = 0; i < n_urgent && next.left < review_quota; ++i) next.cards[next.left++] = urgent[i];
    for (unsigned i = 0; i < n_review && next.left < review_quota; ++i) next.cards[next.left++] = review[i];
    for (unsigned i = 0; i < fresh_quota; ++i) {
        const unsigned other = i + esp_random() % (n_fresh - i);
        const uint16_t card = fresh[other];
        fresh[other] = fresh[i];
        next.cards[next.left++] = card;
    }
    if (!next.left) {
        for (unsigned i = 0; i < n_mastered; ++i) next.cards[next.left++] = mastered[i];
    }
    g_study_error = !next.left || !study::begin(next);
    g_revealed = false;
}

static void handle_key(int pin, bool longp) {
    if (g_page == Page::Books) {
        if (pin == PIN_KEY_MENU) {
            if (g_first_book) {
                if (longp) return;
                if (book_select(g_book_cursor)) {
                    start_study_round();
                    if (!g_study_error) {
#ifndef WC_DEBUG
                        g_prefs.putInt("book", g_book_cursor);
#endif
                        g_first_book = g_book_error = false;
                        g_page = Page::Study;
                        draw_page();
                        maybe_play_current();
                        return;
                    }
                    g_book_error = true;
                } else g_book_error = true;
            } else if (longp || g_book_cursor == book_current()) {
                g_page = Page::Study;
            } else if (book_select(g_book_cursor)) {
#ifndef WC_DEBUG
                g_prefs.putInt("book", g_book_cursor);
#endif
                g_revealed = g_study_error = false;
                g_page = Page::Study;
            } else {
                g_book_error = true;
            }
        } else if (!longp) {
            g_book_error = false;
            g_book_cursor += (pin == PIN_KEY_UP ? -1 : 1);
            if (g_book_cursor < 0) g_book_cursor = books_count() - 1;
            if (g_book_cursor >= books_count()) g_book_cursor = 0;
        }
        draw_page();
        return;
    }
    if (pin == PIN_KEY_UP && longp) {          // 长按上：选书
        g_book_cursor = book_current();
        g_book_error = false;
        g_page = Page::Books;
        draw_page();
        return;
    }
    if (pin == PIN_KEY_MENU && longp) {        // 长按中键：设置 / 从设置返回
        g_page = g_page == Page::Settings ? Page::Study : Page::Settings;
        draw_page();
        return;
    }
    if (g_page == Page::Settings) {
        if (pin == PIN_KEY_MENU) {
            g_page = Page::Study;
        } else if (!longp && g_audio_ready) {
            if (pin == PIN_KEY_UP) {
                g_autoplay = !g_autoplay;
#ifndef WC_DEBUG
                g_prefs.putBool("voice_opt_in", g_autoplay);
#endif
            } else {
                g_vol_shift = g_vol_shift >= 11 ? 8 : g_vol_shift + 1;   // 0 / -6 / -12 / -18 dB
                audio_set(kCarrierPrescale, g_vol_shift);
#ifndef WC_DEBUG
                g_prefs.putInt("vol", g_vol_shift);
#endif
            }
        }
        draw_page();
        return;
    }
    if (g_page == Page::Examples) {
        if (pin == PIN_KEY_MENU) {
            g_page = Page::Study;
            draw_page();
        } else if (pin == PIN_KEY_DOWN && longp) {
            maybe_play_current();
        } else if (!longp) {
            const int next = g_example_page + (pin == PIN_KEY_UP ? -1 : 1);
            if (next >= 0 && next < g_example_pages) {
                g_example_page = next;
                draw_page();
            }
        }
        return;
    }
    // Page::Study
    if (pin == PIN_KEY_DOWN && longp) {
        maybe_play_current();
        return;
    }
    bool card_changed = false;
    if (!longp && !study_has_card()) {
        if (pin == PIN_KEY_MENU) {
            start_study_round();
            card_changed = !g_study_error;
        }
    } else if (!longp && pin == PIN_KEY_MENU) {
        if (!g_revealed) g_revealed = true;
        else if (g_examples_ready) {
            examples_get(study::round().cards[0], g_example, sizeof g_example);
            g_example_page = 0;
            g_page = Page::Examples;
        }
    } else if (!longp && (g_revealed || pin == PIN_KEY_DOWN)) {
        // 未揭晓时，下键是熟词快进；揭晓后才按上下键自评。
        const bool remembered = !g_revealed || pin == PIN_KEY_UP;
        g_study_error = !study::grade(dict_index(study::round().cards[0]), remembered);
        if (!g_study_error) {
            g_revealed = false;
            card_changed = true;
        }
    }
    draw_page();
    if (card_changed) maybe_play_current();
}

static void deep_sleep_now() {
    static bool wake_config_failed = false;
    if (wake_config_failed) return;
    // 只把当前为高电平的键设为低电平唤醒，避免硬件卡低的键阻断深睡或立刻自唤醒。
    uint64_t wake_mask = 0;
    if (digitalRead(PIN_KEY_UP) == HIGH) wake_mask |= (1ULL << PIN_KEY_UP);
    if (digitalRead(PIN_KEY_MENU) == HIGH) wake_mask |= (1ULL << PIN_KEY_MENU);
    if (!wake_mask) return;
    if (((wake_mask & (1ULL << PIN_KEY_UP)) &&
         gpio_set_pull_mode((gpio_num_t)PIN_KEY_UP, GPIO_PULLUP_ONLY) != ESP_OK) ||
        ((wake_mask & (1ULL << PIN_KEY_MENU)) &&
         gpio_set_pull_mode((gpio_num_t)PIN_KEY_MENU, GPIO_PULLUP_ONLY) != ESP_OK) ||
        esp_deep_sleep_enable_gpio_wakeup(wake_mask, ESP_GPIO_WAKEUP_GPIO_LOW) != ESP_OK) {
        diag_stage(DIAG_WAKE_CONFIG_ERROR);
        wake_config_failed = true;  // 本次运行不再尝试入睡，设备仍可使用
        return;
    }
    diag_stage(DIAG_SLEEP);
    audio_mute();
    st7305_off();
    g_prefs.end();
    // 锁存屏幕断电与功放关闭电平，避免深睡时引脚浮空漏电。
    gpio_hold_en((gpio_num_t)PIN_LCD_PWR);
    gpio_hold_en((gpio_num_t)PIN_AMP_EN);
    gpio_deep_sleep_hold_en();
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

#if defined(WC_KEY_DIAG)
static void key_diag_screen(unsigned levels, unsigned presses) {
    st7305_clear(false);
    draw_body(17, "KEY / GPIO TEST");
    draw_rule(24);
    char line[32];
    snprintf(line, sizeof line, "UP:%d   MID:%d   DN:%d", !!(levels & 1), !!(levels & 2), !!(levels & 4));
    draw_body(48, line);
    snprintf(line, sizeof line, "MID PRESSES: %u", presses);
    draw_body(75, line);
    draw_footer("0 = PRESSED", "");
    st7305_flush();
}

void setup() {
    gpio_deep_sleep_hold_dis();
    gpio_hold_dis((gpio_num_t)PIN_LCD_PWR);
    gpio_hold_dis((gpio_num_t)PIN_AMP_EN);
    pinMode(PIN_AMP_EN, OUTPUT); digitalWrite(PIN_AMP_EN, LOW);
    for (const auto &key : g_keys) pinMode(key.pin, INPUT_PULLUP);
    st7305_on();
    st7305_set_invert(false);
}

void loop() {
    static unsigned previous = 8, presses = 0;
    unsigned levels = 0;
    for (unsigned i = 0; i < 3; ++i) levels |= (digitalRead(g_keys[i].pin) == HIGH) << i;
    if (levels != previous) {
        if ((previous & 2) && !(levels & 2)) ++presses;
        previous = levels;
        key_diag_screen(levels, presses);
    }
    delay(10);
}
#elif defined(AUDIO_TEST)
void setup() {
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
            audio_play(0);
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
    gpio_hold_dis((gpio_num_t)PIN_LCD_PWR);
    gpio_hold_dis((gpio_num_t)PIN_AMP_EN);
    analogSetPinAttenuation(PIN_VBAT, ADC_11db);
    pinMode(PIN_AMP_EN, OUTPUT); digitalWrite(PIN_AMP_EN, LOW);
    pinMode(PIN_AUD, OUTPUT); digitalWrite(PIN_AUD, LOW);
    init_keys();
#ifdef WC_DEBUG
    Serial.begin(115200);
#endif

#ifndef WC_DEBUG
    g_prefs.begin("wc", false);
    g_autoplay = g_prefs.getBool("voice_opt_in", false);
    g_vol_shift = g_prefs.getInt("vol", 8);
    if (g_vol_shift < 8 || g_vol_shift > 11) g_vol_shift = 8;
    { int b = g_prefs.getInt("book", -1); if (b >= 0) g_want_book = b; }
#endif
    diag_boot();
    diag_stage(10);
#ifdef WC_KEYPROBE
    diag_report(digitalRead(PIN_KEY_UP) == LOW ? 1 : 0,
                (digitalRead(PIN_KEY_MENU) == LOW ? 1 : 0) | (digitalRead(PIN_KEY_DOWN) == LOW ? 2 : 0));
#endif

    bool ok_db = db_open();
    if (ok_db && g_want_book >= 0) book_select(g_want_book);
    g_examples_ready = ok_db && examples_open();
    diag_stage(11);
    const bool ok_pk = pack_ready();
    diag_stage(12);
#ifndef WC_NO_AUDIO
    if (ok_db) g_audio_ready = audio_init();
#endif
    diag_report((ok_db ? 1u : 0u) | (ok_pk ? 2u : 0u) | (g_audio_ready ? 4u : 0u), (uint32_t)db_count());
    if (g_audio_ready) audio_set(kCarrierPrescale, g_vol_shift);
#ifndef WC_NO_AUDIO
    else if (ok_db) diag_stage(32);
#endif
    if (!ok_db) {
        diag_stage(30);
        st7305_on(); st7305_clear(false); st7305_text(6, 20, "NO DB", 2, true); st7305_flush(); st7305_off();
        while (1) delay(1000);
    }
#ifdef WC_DEBUG
    if (pack_ready() && pack_count() != db_count()) Serial.printf("警告: 本书 %d 词，读音包 %d 词\n", db_count(), pack_count());
#endif
#if !defined(WC_DEBUG) && !defined(WC_SELFTEST) && !defined(WC_MB_SELFTEST) && !defined(WC_FB_SCAN) && !defined(WC_AUDIO_SCAN)
    g_study_ready = study::open(db_crc(), dict_count());
    if (!g_study_ready) {
        diag_stage(31);
        st7305_on(); st7305_clear(false); st7305_text(6, 20, "NO STUDY", 2, true); st7305_flush(); st7305_off();
        while (1) delay(1000);
    }
    if (study::has_progress()) {
        if (g_want_book < 0 && study::round().left) book_select(study::round().book);
        g_page = Page::Study;
    } else {
        g_first_book = true;
        g_book_cursor = book_current();
        g_page = Page::Books;
    }
#endif

#ifdef WC_MB_SELFTEST
    {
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
            g_test_idx = words[i] < db_count() ? words[i] : 0;
            g_revealed = true;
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
    {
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
        g_test_idx = 0;
        g_revealed = true;
        draw_page();
        const bool first = audio_play(g_test_idx);
#ifdef WC_DBG_REPORT
        dbg_report4((uint32_t)pack_count(), (uint32_t)audio_dbg(0), (uint32_t)audio_dbg(1), (uint32_t)((audio_dbg(2) & 0xFFFF) | ((audio_dbg(3) & 0xFF) << 16) | (first ? 0x80000000u : 0)));
#endif
        g_test_idx = 1;
        draw_page();
        const bool second = audio_play(g_test_idx);
        diag_stage(9);
        diag_selftest(first, second);
    }
#endif
#ifdef WC_DEBUG
    Serial.printf("MVP 就绪：%d 词\n", db_count());
#endif
#if !defined(WC_FB_SCAN) && !defined(WC_AUDIO_SCAN) && !defined(WC_SELFTEST)
    // 冷启动时若已开读音则播当前学习词；唤醒或异常重启保持安静。
    if (g_page == Page::Study && esp_reset_reason() == ESP_RST_POWERON) maybe_play_current();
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
    if (db_get(g_test_idx, &w, &ph, &cn)) Serial.printf("word[%d] %s | %s | %s\n", g_test_idx, w, ph, cn);
}
static void debug_cmd() {
    while (Serial.available()) {
        int c = Serial.read();
        if (c == 'n') { g_test_idx = (g_test_idx + 1) % db_count(); g_revealed = true; draw_page(); ui_dump(); }
        else if (c == 'p') { g_test_idx = (g_test_idx + db_count() - 1) % db_count(); g_revealed = true; draw_page(); ui_dump(); }
        else if (c == 's') { Serial.println("play..."); audio_play(g_test_idx); Serial.println("done"); }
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
    if (now - last_key >= IDLE_SLEEP_MS) {
        bool settled = true;
        for (const auto &k : g_keys) {
            if (now - k.t_change < 20) settled = false;
        }
        if (settled) deep_sleep_now();
    }
    // 只在电量变化达迟滞阈值时刷新界面，不重置按键空闲计时。
    if (refresh_battery()) draw_page();
    st7305_tick();
    delay(8);
}
#endif
