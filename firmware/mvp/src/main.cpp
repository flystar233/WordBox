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
#include "net.h"
#include "diag.h"
#include "st7305.h"
#include "font12l.h"
#include "font_body.h"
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

// 按字形实际包围盒取竖直范围：字体基线下沉和上伸量各不相同，写死数字会让文字偏上或偏下。
template <typename G>
static void text_extent(const char *s, const G *g, int n, int *top, int *bottom) {
    int t = 0, b = 0;
    bool any = false;
    while (*s) {
        const int cp = u8_next(s);
        const G *gl = glyph_find(g, n, cp);
        if (gl) {
            if (!any) { t = gl->yoff; b = gl->yoff + gl->h; any = true; }
            else {
                if (gl->yoff < t) t = gl->yoff;
                if (gl->yoff + gl->h > b) b = gl->yoff + gl->h;
            }
        }
    }
    *top = t;
    *bottom = b;
}

// 在 [row_y, row_y + row_h) 里竖直居中画一行文字
static void text_center(int x, int row_y, int row_h, const char *s, bool black) {
    int top = 0, bottom = 0;
    text_extent(s, font_examples_glyphs, font_examples_count, &top, &bottom);
    const int baseline = row_y + (row_h - (bottom - top)) / 2 - top;
    text_draw(x, baseline, s, font_examples_glyphs, font_examples_count, font_examples_bits, black);
}

static int text_w_px(const char *s) { return text_w(s, font_examples_glyphs, font_examples_count); }

static void text_center_right(int right, int row_y, int row_h, const char *s, bool black) {
    text_center(right - text_w_px(s), row_y, row_h, s, black);
}

// ---------- 词库与学习状态 ----------
static Preferences g_prefs;
enum class Page { Study, Examples, Settings, Books, AudioPrompt };
static Page g_page = Page::Study;
static bool g_study_ready = false, g_revealed = false, g_study_error = false;
static bool g_first_book = false;
static char g_net_error[64] = "";
static char g_wifi_ssid[33] = "";
static bool g_wifi_configured = false;
static uint32_t g_last_key_ms = 0;
// 空闲深睡时长，可在设置页循环切换：1 / 5 / 10 / 30 / 关闭。0 表示不休眠。
static const uint16_t kSleepMinutes[] = {1, 5, 10, 30, 0};
static constexpr int kSleepChoices = sizeof(kSleepMinutes) / sizeof(kSleepMinutes[0]);
static int g_sleep_idx = 2;                  // 默认 10 分钟
static uint32_t idle_sleep_ms() { return kSleepMinutes[g_sleep_idx] * 60000u; }
static bool sleep_disabled() { return kSleepMinutes[g_sleep_idx] == 0; }
static bool g_autoplay = false;
static bool g_audio_ready = false;
static bool g_book_error = false;
static int g_book_cursor = 0;
static int g_want_book = -1;
static int g_book_mastered[24] = {};
static constexpr uint32_t LONG_PRESS_MS = 500;
static constexpr uint32_t KEY_DEBOUNCE_MS = 30;   // 引脚稳定多久才算一次有效电平
static constexpr uint32_t KEY_MIN_PRESS_MS = 50;  // 短于此时长的脉冲视为干扰，直接丢弃
static int g_vol_shift = 8;                  // 8 = 0dB（默认最大声）；9/10/11 = -6/-12/-18dB
static int g_settings_cursor = 0;            // 设置页当前行：0 读音 / 1 音量 / 2 Wi-Fi / 3 深睡
static constexpr int kSettingsRows = 4;
static constexpr int kCarrierPrescale = 5;   // 80MHz/5 = 16MHz 载波，噪声更低
static bool g_examples_ready = false;
static char g_example[2048];
static int g_example_page = 0;
static int g_example_pages = 1;
#if defined(WC_DEBUG) || defined(WC_FB_SCAN) || defined(WC_SELFTEST)
static int g_test_idx = 0;
#endif

static void draw_body(int y, const char *text) {
    text_draw(8, y, text, font_examples_glyphs, font_examples_count, font_examples_bits, true);
}

static void draw_rule(int y) {
    // 细腻虚点线，降低视觉噪音，让焦点集中在词头与正文。
    for (int x = 8; x < view_w() - 8; x += 3) lpix(x, y, true);
}

static void draw_rrect_fill(int x, int y, int w, int h, bool black = true) {
    for (int row = 0; row < h; ++row) {
        const int inset = (w >= 4 && h >= 4 && (row == 0 || row == h - 1)) ? 1 : 0;
        for (int col = inset; col < w - inset; ++col) lpix(x + col, y + row, black);
    }
}

static void draw_rrect_frame(int x, int y, int w, int h, bool black = true) {
    if (w < 3 || h < 3) return;
    for (int col = 1; col < w - 1; ++col) {
        lpix(x + col, y, black);
        lpix(x + col, y + h - 1, black);
    }
    for (int row = 1; row < h - 1; ++row) {
        lpix(x, y + row, black);
        lpix(x + w - 1, y + row, black);
    }
}

static void draw_bitmap9(int x, int y, const uint16_t rows[9], bool black) {
    for (int r = 0; r < 9; ++r) {
        for (int c = 0; c < 9; ++c) {
            if (rows[r] & (1u << (8 - c))) lpix(x + c, y + r, black);
        }
    }
}

static void draw_icon_speaker(int x, int y, bool black = true) {
    static constexpr uint16_t kSpk[9] = {
        0b000010000,
        0b000110100,
        0b011110010,
        0b011110101,
        0b011110101,
        0b011110101,
        0b011110010,
        0b000110100,
        0b000010000,
    };
    draw_bitmap9(x, y, kSpk, black);
}

static void draw_icon_moon(int x, int y, bool black = true) {
    static constexpr uint16_t kMoon[9] = {
        0b000111000,
        0b011110000,
        0b111100000,
        0b111000000,
        0b111000000,
        0b111000000,
        0b111100001,
        0b011111110,
        0b001111100,
    };
    draw_bitmap9(x, y, kMoon, black);
}

static void draw_toggle_pill(int right_x, int y, bool on, bool black = true) {
    constexpr int w = 24, h = 12;
    const int x = right_x - w;
    if (black) {
        if (on) {
            draw_rrect_fill(x, y, w, h, true);
            draw_rrect_fill(x + w - 10, y + 2, 8, 8, false);
        } else {
            draw_rrect_frame(x, y, w, h, true);
            draw_rrect_fill(x + 2, y + 2, 8, 8, true);
        }
    } else {
        // 选中行反白：开关用白色描边/填充
        if (on) {
            draw_rrect_fill(x, y, w, h, false);
            draw_rrect_fill(x + w - 10, y + 2, 8, 8, true);
        } else {
            draw_rrect_frame(x, y, w, h, false);
            draw_rrect_fill(x + 2, y + 2, 8, 8, false);
        }
    }
}

static void draw_vol_bars(int right_x, int baseline, int level, bool black = true) {
    // 4 格阶梯柱（level 1..4 对应 -18/-12/-6/0 dB），总宽 4*3 + 3*2 = 18 px
    const int x0 = right_x - 18;
    for (int i = 0; i < 4; ++i) {
        const int bh = 4 + i * 2;
        const int bx = x0 + i * 5;
        const int by = baseline - bh + 1;
        if (i < level) {
            for (int r = 0; r < bh; ++r)
                for (int c = 0; c < 3; ++c) lpix(bx + c, by + r, black);
        } else {
            for (int c = 0; c < 3; ++c) { lpix(bx + c, by, black); lpix(bx + c, by + bh - 1, black); }
            for (int r = 0; r < bh; ++r) { lpix(bx, by + r, black); lpix(bx + 2, by + r, black); }
        }
    }
}

static int draw_keycap(int x, int baseline, char sym) {
    // 11x11 圆角反白微型键帽，视觉直接对应机身顶部三颗实体键
    const int y = baseline - 9;
    draw_rrect_fill(x, y, 11, 11, true);
    if (sym == 'U') {
        for (int r = 0; r < 4; ++r)
            for (int c = 5 - r; c <= 5 + r; ++c) lpix(x + c, y + 3 + r, false);
    } else if (sym == 'D') {
        for (int r = 0; r < 4; ++r)
            for (int c = 2 + r; c <= 8 - r; ++c) lpix(x + c, y + 4 + r, false);
    } else {
        draw_rrect_fill(x + 3, y + 3, 5, 5, false);
    }
    return 11;
}

static int draw_key_hint(int x, int baseline, char sym, const char *label) {
    x += draw_keycap(x, baseline, sym) + 3;
    text_draw(x, baseline, label, font_examples_glyphs, font_examples_count, font_examples_bits, true);
    return x + text_w(label, font_examples_glyphs, font_examples_count);
}

static void draw_key_hint_right(int right_x, int baseline, char sym, const char *label) {
    const int w = 11 + 3 + text_w(label, font_examples_glyphs, font_examples_count);
    draw_key_hint(right_x - w, baseline, sym, label);
}

static void draw_footer(const char *hint, const char *count) {
    const int baseline = view_h() - 4;
    draw_rule(baseline - 13);
    if (*hint) draw_body(baseline, hint);
    if (*count) {
        const int width = text_w(count, font_examples_glyphs, font_examples_count);
        text_draw(view_w() - 8 - width, baseline, count, font_examples_glyphs,
                  font_examples_count, font_examples_bits, true);
    }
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

// 详解正文的折行：按 font_body 的字宽把 g_example 折成若干行。
// 空行（段落分隔）会把行号对齐到页边界，让每个义项/例句从新页开始。
// 返回。 out 为 nullptr 时只统计行数，不记录内容。
struct ExLine { const char *p; int n; };
static int wrap_example(ExLine *out, int cap, int rows) {
    int row = 0;
    const char *p = g_example;
    while (*p) {
        const char *start = p, *space = nullptr;
        int width = 0;
        while (*p && *p != '\n') {
            const char *next = p;
            const int cp = u8_next(next);
            const auto *glyph = glyph_find(font_body_glyphs, font_body_count, cp);
            const int advance = glyph ? glyph->w + 1 : 7;
            if (p != start && width + advance > view_w() - 16) break;
            width += advance;
            if (cp == ' ') space = p;
            p = next;
        }
        if (*p && *p != '\n' && *p != ' ' && space && space > start) p = space;
        if (out && row / rows == g_example_page && row % rows < 1 + rows && cap > 0) {
            // 只在当前页范围内收集
            const int slot = row - g_example_page * rows;
            if (slot >= 0 && slot < cap) {
                out[slot].p = start;
                out[slot].n = static_cast<int>(p - start);
            }
        }
        ++row;
        while (*p == ' ') ++p;
        if (*p == '\n') {
            ++p;
            if (*p == '\n') {
                while (*p == '\n') ++p;
                if (*p) row = ((row + rows - 1) / rows) * rows;
            }
        }
    }
    return row;
}

static void draw_examples(const char *word) {
    // 正文用 14px Medium（font_body）：圆体在 12px/1bpp 下笔画会糊在一起。
    constexpr int rows = 4;
    constexpr int line_h = 16;   // 4 行时总高 62px，正好等于可用高度，不会溢出下边界
    constexpr int body_top = 38;              // 词头分隔线下方
    const int body_bottom = view_h() - 22;    // 页脚上方
    // 顶部左侧留给标题，右侧为电量图标与数字预留 60 px，避免重叠。
    const int title_maxw = view_w() - 68;
    if (glyph_text_right(word, font20_glyphs, font20_count) <= title_maxw) {
        text_draw(8, 22, word, font20_glyphs, font20_count, font20_bits, true);
    } else if (glyph_text_right(word, font_examples_glyphs, font_examples_count) <= title_maxw) {
        draw_body(18, word);
    } else {
        char label[132];
        truncate_label(word, title_maxw, font_examples_glyphs, font_examples_count, label, sizeof label);
        draw_body(18, label);
    }
    draw_rule(26);
    if (!*g_example) draw_body(52, g_examples_ready ? "无详解" : "未安装详解包");

    const int total = wrap_example(nullptr, 0, rows);
    g_example_pages = total ? (total + rows - 1) / rows : 1;

    // 收集当前页的几行，按实际高度垂直居中
    ExLine lines[rows] = {};
    wrap_example(lines, rows, rows);
    int shown = 0;
    while (shown < rows && lines[shown].p && lines[shown].n > 0) ++shown;

    if (shown) {
        const int used = line_h * (shown - 1) + 14;   // 14 = 最后一行字形高
        const int avail = body_bottom - body_top;
        int y0 = body_top + (avail - used) / 2;
        if (y0 < body_top) y0 = body_top;
        for (int i = 0; i < shown; ++i) {
            char line[256];
            if (lines[i].n < static_cast<int>(sizeof line)) {
                memcpy(line, lines[i].p, lines[i].n);
                line[lines[i].n] = 0;
                text_draw(8, y0 + line_h * i, line,
                          font_body_glyphs, font_body_count, font_body_bits, true);
            }
        }
    }
    const int baseline = view_h() - 4;
    draw_rule(baseline - 13);
    draw_key_hint(8, baseline, 'M', "返回");
    if (total) {
        char foot[24];
        snprintf(foot, sizeof foot, "%d/%d", g_example_page + 1, g_example_pages);
        const int fw = text_w(foot, font_examples_glyphs, font_examples_count);
        const int rx = view_w() - 8;
        text_draw(rx - fw, baseline, foot, font_examples_glyphs, font_examples_count, font_examples_bits, true);
        if (g_example_pages > 1 && g_example_pages <= 6) {
            const int dots_w = g_example_pages * 7 - 3;
            const int dx0 = rx - fw - 7 - dots_w;
            for (int i = 0; i < g_example_pages; ++i) {
                if (i == g_example_page) draw_rrect_fill(dx0 + i * 7, baseline - 6, 4, 4, true);
                else draw_rrect_frame(dx0 + i * 7, baseline - 6, 4, 4, true);
            }
        }
    }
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

static int count_book_mastered(int book) {
    if (!g_study_ready || book < 0 || book >= books_count()) return 0;
    const int total = book_words(book);
    const unsigned dcount = dict_count();
    uint32_t ids[128];
    int mastered = 0;
    for (int base = 0; base < total; base += 128) {
        const int got = book_read_words_for(book, base, ids, 128);
        if (got <= 0) break;
        for (int j = 0; j < got; ++j) {
            if (ids[j] < dcount && study::state(ids[j]) == 1) ++mastered;
        }
    }
    return mastered;
}

static void refresh_books_mastered() {
    const int n = books_count();
    for (int i = 0; i < n && i < 24; ++i) g_book_mastered[i] = count_book_mastered(i);
}

static void draw_books() {
    draw_body(14, g_first_book ? "请选择一本词书" : "词书");
    draw_rule(20);
    const int count = books_count();
    constexpr int rows = 4, row_h = 19;
    const int last_start = count > rows ? count - rows : 0;
    int first = g_book_cursor > 0 ? g_book_cursor - 1 : 0;
    if (first > last_start) first = last_start;
    const bool has_bar = count > rows;
    const int row_right = has_bar ? view_w() - 14 : view_w() - 8;
    for (int row = 0; row < rows && first + row < count; ++row) {
        const int i = first + row, y = 24 + row * row_h;
        const bool selected = i == g_book_cursor;
        if (selected) draw_rrect_fill(8, y, row_right - 8, row_h - 2, true);
        const char *name = book_name(i);
        panel_text(14, y + 13, name, !selected);
        int tag_x = 14 + text_w(name, font_examples_glyphs, font_examples_count) + 5;
        if (book_has_audio(i)) {
            draw_icon_speaker(tag_x, y + 4, !selected);
            tag_x += 12;
        }
        char words[24];
        const int done = (i >= 0 && i < 24) ? g_book_mastered[i] : 0;
        if (done > 0) snprintf(words, sizeof words, "%d/%d", done, book_words(i));
        else snprintf(words, sizeof words, "%d 词", book_words(i));
        const int ww = text_w(words, font_examples_glyphs, font_examples_count);
        const int words_left = row_right - 5 - ww;
        if (!g_first_book && i == book_current() && tag_x + 28 < words_left) {
            panel_text(tag_x, y + 13, "当前", !selected);
        }
        panel_text(words_left, y + 13, words, !selected);
    }
    // 右侧极细滚动条，直观呈现 15 本书所在窗口位置。
    if (has_bar) {
        const int bx = view_w() - 9, by0 = 25, bh = rows * row_h - 4;
        for (int y = by0; y < by0 + bh; y += 3) lpix(bx, y, true);
        const int thumb_h = (bh * rows) / count < 10 ? 10 : (bh * rows) / count;
        const int thumb_y = by0 + ((bh - thumb_h) * first) / last_start;
        for (int y = thumb_y; y < thumb_y + thumb_h; ++y) { lpix(bx, y, true); lpix(bx + 1, y, true); }
    }
    const int baseline = view_h() - 4;
    draw_rule(baseline - 13);
    if (g_book_error) {
        draw_body(baseline, g_first_book ? "无法开始学习，请重试" : "无法打开词书");
    } else {
        int x = 8;
        x += draw_keycap(x, baseline, 'U') + 2;
        x = draw_key_hint(x, baseline, 'D', "选择") + 10;
        draw_key_hint(x, baseline, 'M', g_first_book ? "开始" : "确认");
    }
    char position[24];
    snprintf(position, sizeof position, "%d/%d", g_book_cursor + 1, count);
    panel_right(view_w() - 8, baseline, position);
}

static void refresh_wifi_summary() {
    net::Config cfg{};
    g_wifi_configured = net::load_config(cfg);
    snprintf(g_wifi_ssid, sizeof g_wifi_ssid, "%s", g_wifi_configured ? cfg.ssid : "");
}

static void draw_settings() {
    draw_body(14, "设置");
    draw_rule(20);
    // 每行一条：上下键移动高亮，中键确定。选中行反白显示。
    // 行高与文字都按实际字形包围盒居中，不依赖字体基线。
    static constexpr int row_top[kSettingsRows] = {24, 45, 66, 87};
    static constexpr int row_h = 21;
    const int sel = g_settings_cursor;
    for (int i = 0; i < kSettingsRows; ++i) {
        if (i == sel) draw_rrect_fill(7, row_top[i], view_w() - 14, row_h, true);
    }
    auto on_row = [&](int i) { return i != sel; };   // 选中行反白，文字用白画

    // 第 1 行：单词读音 + 像素拨动开关
    draw_icon_speaker(10, row_top[0] + 6, on_row(0));
    text_center(23, row_top[0], row_h, "单词读音", on_row(0));
    if (!g_audio_ready) {
        text_center_right(view_w() - 10, row_top[0], row_h, "不可用", on_row(0));
    } else {
        draw_toggle_pill(view_w() - 10, row_top[0] + 5, g_autoplay, on_row(0));
        text_center_right(view_w() - 39, row_top[0], row_h, g_autoplay ? "开" : "关", on_row(0));
    }
    // 第 2 行：音量 + 4 格阶梯柱
    text_center(10, row_top[1], row_h, "音量", on_row(1));
    if (!g_audio_ready) {
        text_center_right(view_w() - 10, row_top[1], row_h, "--", on_row(1));
    } else {
        const int level = 12 - g_vol_shift;  // 8→4, 9→3, 10→2, 11→1
        text_center_right(view_w() - 34, row_top[1], row_h, [&] {
            static char volume[16];
            snprintf(volume, sizeof volume, "%d dB", (8 - g_vol_shift) * 6);
            return volume;
        }(), on_row(1));
        draw_vol_bars(view_w() - 10, row_top[1] + 16, level, on_row(1));
    }
    // 第 3 行：Wi-Fi 配网
    text_center(10, row_top[2], row_h, "Wi-Fi", on_row(2));
    {
        char ssid_fit[36];
        const char *label = "未配置";
        if (g_wifi_configured) {
            if (text_w(g_wifi_ssid, font_examples_glyphs, font_examples_count) <= 165) label = g_wifi_ssid;
            else {
                truncate_label(g_wifi_ssid, 165, font_examples_glyphs, font_examples_count, ssid_fit, sizeof ssid_fit);
                label = ssid_fit;
            }
        }
        text_center_right(view_w() - 10, row_top[2], row_h, label, on_row(2));
    }
    // 第 4 行：深睡
    draw_icon_moon(10, row_top[3] + 6, on_row(3));
    text_center(23, row_top[3], row_h, "深睡", on_row(3));
    char sleep_hint[32];
    if (sleep_disabled()) snprintf(sleep_hint, sizeof sleep_hint, "关闭");
    else snprintf(sleep_hint, sizeof sleep_hint, "%u 分钟", static_cast<unsigned>(kSleepMinutes[g_sleep_idx]));
    text_center_right(view_w() - 10, row_top[3], row_h, sleep_hint, on_row(3));
    const int baseline = view_h() - 4;
    draw_rule(baseline - 13);
    int x = draw_key_hint(8, baseline, 'U', "选择") + 8;
    x = draw_key_hint(x, baseline, 'D', "选择") + 8;
    draw_key_hint(x, baseline, 'M', "确定");
    draw_key_hint_right(view_w() - 8, baseline, 'M', "长按退出");
}

static void draw_audio_prompt() {
    draw_body(14, book_name(book_current()));
    draw_rule(20);
    if (g_net_error[0]) {
        panel_text(10, 46, g_net_error);
        panel_text(10, 68, "按中键重试，或按下键直接学习");
    } else if (!g_wifi_configured) {
        panel_text(10, 46, "本书本地无读音");
        panel_text(10, 68, "按中键开启手机热点完成 Wi-Fi 配网");
    } else {
        panel_text(10, 46, "本书本地无读音");
        panel_text(10, 68, "联网下载并替换当前设备读音？");
    }
    const int baseline = view_h() - 4;
    draw_rule(baseline - 13);
    draw_key_hint(8, baseline, 'D', "跳过直接学");
    draw_key_hint_right(view_w() - 8, baseline, 'M', g_wifi_configured ? "联网下载" : "先配网");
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
    const int iw = 18, ih = 10;
    const int ix = view_w() - 8 - iw - 2, iy = 4;
    draw_rrect_frame(ix, iy, iw, ih, true);
    for (int y = 3; y < ih - 3; ++y) { lpix(ix + iw, iy + y, true); lpix(ix + iw + 1, iy + y, true); }
    const int fill = ((iw - 4) * pct + 50) / 100;
    for (int x = 0; x < fill && x < iw - 4; ++x)
        for (int y = 2; y < ih - 2; ++y) lpix(ix + 2 + x, iy + y, true);
    char txt[8];
    snprintf(txt, sizeof txt, "%d", pct);
    panel_right(ix - 4, iy + 9, txt);
}

static void draw_title(const char *word, const Glyph *glyphs, int count, const uint8_t *bits, bool centered) {
    if (!centered) {
        text_draw(10, 45, word, glyphs, count, bits, true);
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
    if (left < right) text_draw((view_w() - left - right) / 2, (20 + view_h() - 18 - top - bottom) / 2,
                                 word, glyphs, count, bits, true);
}

// 字号 → 实际字形高度（字形的 yoff 从 -h 到 0，高度就是 |最小 yoff|）。
// 布局算高度时要用这个，不能用名义字号：font32 名义 32px，实际只有 29px 高。
static constexpr int kHeadH40 = 36, kHeadH32 = 29, kHeadH26 = 23, kHeadH20 = 18;
static constexpr int head_height_of(int size) {
    return size == 40 ? kHeadH40 : size == 32 ? kHeadH32 : size == 26 ? kHeadH26 : kHeadH20;
}

// 这个词最长能用多大字号（只看宽度）。返回 40/32/26/20。
static int headword_width_limit(const char *word) {
    const int maxw = view_w() - 20;
    if (glyph_text_right(word, font40_glyphs, font40_count) <= maxw) return 40;
    if (glyph_text_right(word, font32_glyphs, font32_count) <= maxw) return 32;
    if (glyph_text_right(word, font26_glyphs, font26_count) <= maxw) return 26;
    return 20;
}

// 词头：按宽度和指定上限选字号，返回实际用的字号（也就是字形高度）。
// max_size 用来配合竖直布局，内容多时压小字号。
static int draw_headword_at(const char *word, int base, bool centered, int max_size) {
    const int maxw = view_w() - 20;
    const Glyph *g; int n; const uint8_t *b; int size;
    if (max_size >= 40 && glyph_text_right(word, font40_glyphs, font40_count) <= maxw) {
        g = font40_glyphs; n = font40_count; b = font40_bits; size = 40;
    } else if (max_size >= 32 && glyph_text_right(word, font32_glyphs, font32_count) <= maxw) {
        g = font32_glyphs; n = font32_count; b = font32_bits; size = 32;
    } else if (max_size >= 26 && glyph_text_right(word, font26_glyphs, font26_count) <= maxw) {
        g = font26_glyphs; n = font26_count; b = font26_bits; size = 26;
    } else {
        g = font20_glyphs; n = font20_count; b = font20_bits; size = 20;
        if (glyph_text_right(word, font20_glyphs, font20_count) > maxw) {
            char label[132];
            truncate_label(word, maxw, font20_glyphs, font20_count, label, sizeof label);
            text_draw(8, base, label, g, n, b, true);
            return size;
        }
    }
    const int x = centered ? (view_w() - glyph_text_right(word, g, n)) / 2 : 8;
    text_draw(x, base, word, g, n, b, true);
    return size;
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
    const int cur = book_current();
    const char *bname = book_name(cur);
    panel_text(8, 13, bname);
    char progress[24] = "";
    int prog_left = view_w() - 60;
    const int total = db_count();
    const int done = (cur >= 0 && cur < 24) ? g_book_mastered[cur] : 0;
    if (total > 0) {
        snprintf(progress, sizeof progress, "%d/%d", done, total);
        const int pw = text_w(progress, font_examples_glyphs, font_examples_count);
        prog_left = view_w() - 60 - pw;
        panel_text(prog_left, 13, progress);
    }
    if (study_has_card()) {
        const uint8_t st = study::state(dict_index(study::round().cards[0]));
        if (st == 2 || st == 3) {
            const int bx = 8 + text_w(bname, font_examples_glyphs, font_examples_count) + 5;
            const int bw = text_w("复习", font_examples_glyphs, font_examples_count) + 6;
            if (bx + bw + 4 < prog_left) {
                draw_rrect_fill(bx, 3, bw, 12, true);
                panel_text(bx + 3, 13, "复习", false);
            }
        }
    }
    // 顶栏下方 2 px 全宽极细学习进度轨（虚点底轨 + 已掌握实心段）
    const int track_x = 8, track_w = view_w() - 16;
    for (int x = track_x; x < track_x + track_w; x += 3) lpix(x, 19, true);
    if (total > 0 && done > 0) {
        int fill = static_cast<int>((static_cast<int64_t>(track_w) * done) / total);
        if (fill < 2) fill = 2;
        if (fill > track_w) fill = track_w;
        for (int x = track_x; x < track_x + fill; ++x) { lpix(x, 18, true); lpix(x, 19, true); }
    }

    const int baseline = view_h() - 4;
    if (!g_revealed) {
        draw_headword(w, true);
        draw_rule(baseline - 13);
        if (g_study_error) {
            draw_body(baseline, "保存失败，请重试");
        } else if (study::can_undo()) {
            int x = draw_key_hint(8, baseline, 'U', "撤销") + 10;
            draw_key_hint(x, baseline, 'D', "跳过");
        } else {
            draw_key_hint(8, baseline, 'D', "已熟跳过");
        }
        draw_key_hint_right(view_w() - 8, baseline, 'M', "释义");
        return;
    }

    // 先把释义折好行，知道要占几行，才能把「词头 + 音标 + 释义」作为一个整体垂直居中。
    // 14px 字，行距 16px，最多 3 行。
    constexpr int kBodyLineH = 16, kBodyMaxLines = 3, kBodyGlyphH = 14;
    char lines[kBodyMaxLines][256];
    int nlines = 0;
    {
        const int maxw = view_w() - 20;
        const char *p = cn;
        while (*p && nlines < kBodyMaxLines) {
            const char *start = p;
            int wpx = 0;
            const char *last_break = nullptr;
            while (*p) {
                const char *q = p;
                const int cp = u8_next(q);
                if (cp == '\n') break;
                const auto *gl = glyph_find(font_body_glyphs, font_body_count, cp);
                const int adv = gl ? gl->w + 1 : 7;
                if (p != start && wpx + adv > maxw) break;
                wpx += adv;
                // 空格断在空格前，标点断在标点后，避免逗号/分号落到下一行行首。
                if (cp == ' ') last_break = p;
                else if (cp == ',' || cp == ';' || cp == 0xFF0C || cp == 0xFF1B) last_break = q;
                p = q;
            }
            if (*p && *p != '\n' && last_break && last_break > start) p = last_break;
            int len = static_cast<int>(p - start);
            if (len > 255) len = 255;
            memcpy(lines[nlines], start, len);
            lines[nlines][len] = 0;
            ++nlines;
            if (*p == '\n') p++;
            while (*p == ' ') p++;
        }
    }

    // 竖直布局。屏幕高 122，扣掉顶栏和页脚只剩约 81px。
    // 词头最大 26px：32px 的字头会把中文释义压成一行，主次失衡——这是他明确指出的问题。
    constexpr int kHeadMaxSize = 26;
    const int area_top = 24;                  // 顶栏进度轨（y=19）之下
    const int area_bottom = baseline - 13;    // 页脚线上方
    const int avail = area_bottom - area_top;
    const int mid_h = *ph ? 21 : 13;          // 词头基线到释义首行字形顶的距离
                                              // 有音标：+13 音标基线 +16 分隔线 +5 = 21；无音标：+8 +5 = 13
    int body_h = nlines ? kBodyLineH * (nlines - 1) + kBodyGlyphH : 0;

    // 词头字号：不超过 26px，也不超过词长允许的值，再按剩余高度降。
    int head_size = headword_width_limit(w);
    if (head_size > kHeadMaxSize) head_size = kHeadMaxSize;
    while (head_size > 20 && head_height_of(head_size) + mid_h + body_h > avail) {
        head_size = head_size == 26 ? 20 : 20;
    }
    if (head_height_of(head_size) + mid_h + body_h > avail) head_size = 20;
    while (nlines > 1 && head_height_of(head_size) + mid_h + body_h > avail) {
        --nlines;
        body_h = kBodyLineH * (nlines - 1) + kBodyGlyphH;
    }

    const int head_h = head_height_of(head_size);
    const int content_h = head_h + mid_h + body_h;
    int top = area_top + (avail - content_h) / 2;
    if (top < area_top) top = area_top;

    // 词头基线：字形从基线向上 head_h 像素
    const int head_base = top + head_h;
    draw_headword_at(w, head_base, false, head_size);

    // 音标行：基线在词头基线下方 13px（12px 字，留 1px 间隙），分隔线再下 4px
    int y_body;
    if (*ph) {
        text_draw(10, head_base + 13, ph, font12l_glyphs, font12l_count, font12l_bits, true);
        draw_rule(head_base + 16);
        y_body = head_base + 16 + 5;          // 分隔线下方 5px 开始释义
    } else {
        draw_rule(head_base + 8);
        y_body = head_base + 8 + 5;
    }
    // 释义逐行画：y_body 是首行字形顶，text_draw 的 y 是基线
    for (int i = 0; i < nlines; ++i) {
        text_draw(10, y_body + kBodyGlyphH + kBodyLineH * i, lines[i],
                  font_body_glyphs, font_body_count, font_body_bits, true);
    }
    draw_rule(baseline - 13);
    if (g_study_error) {
        draw_body(baseline, "保存失败，请重试");
    } else {
        int x = draw_key_hint(8, baseline, 'U', "记得") + 10;
        draw_key_hint(x, baseline, 'D', "忘了");
    }
    if (g_examples_ready) draw_key_hint_right(view_w() - 8, baseline, 'M', "详解");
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
    else if (g_page == Page::AudioPrompt) draw_audio_prompt();
    else if (index < 0) {
        panel_text(8, 14, book_name(book_current()));
        draw_rule(20);
        char status[40];
        snprintf(status, sizeof status, "本轮记得 %u 词", unsigned(r.passed));
        panel_text(10, 56, r.passed && r.book == book_current() ? status : "开始学习");
        if (g_study_error) panel_text(10, 80, "保存失败，请重试");
        const int baseline = view_h() - 4;
        draw_rule(baseline - 13);
        draw_key_hint(8, baseline, 'M', "下一轮");
        draw_key_hint_right(view_w() - 8, baseline, 'U', "长按词书");
    } else draw_study_card(w, ph, cn);
    draw_battery();
    st7305_flush();
#if defined(WC_FB_DUMP) || defined(WC_FB_SCAN)
    fb_dump(0);
#endif
}

static void maybe_play_current() {
    if (g_autoplay && g_audio_ready && study_has_card()) {
        audio_start(study::round().cards[0]);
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

static bool g_cancel_armed = false;
static uint32_t g_cancel_low_ms = 0;

static void reset_cancel_watch() {
    g_cancel_armed = digitalRead(PIN_KEY_MENU) == HIGH;
    g_cancel_low_ms = 0;
}

static bool wifi_cancel_pressed() {
    st7305_tick();
    const bool high = digitalRead(PIN_KEY_MENU) == HIGH;
    if (high) {
        g_cancel_armed = true;
        g_cancel_low_ms = 0;
        return false;
    }
    if (!g_cancel_armed) return false;
    if (!g_cancel_low_ms) g_cancel_low_ms = millis();
    return millis() - g_cancel_low_ms >= 35u;
}

static void draw_net_screen(const char *title, const char *detail, uint32_t done, uint32_t total) {
    st7305_clear(false);
    draw_body(14, "Wi-Fi");
    draw_rule(20);
    panel_text(10, 44, title);
    if (detail && *detail) panel_text(10, 62, detail);
    if (total > 0) {
        const int bx = 10, by = 74, bw = view_w() - 20, bh = 12;
        draw_rrect_frame(bx, by, bw, bh, true);
        int fill = static_cast<int>((static_cast<uint64_t>(bw - 4) * done) / total);
        if (fill > bw - 4) fill = bw - 4;
        if (fill > 0) draw_rrect_fill(bx + 2, by + 2, fill, bh - 4, true);
        char stat[40];
        const unsigned pct = static_cast<unsigned>((static_cast<uint64_t>(done) * 100u) / total);
        snprintf(stat, sizeof stat, "%u / %u KB   %u%%",
                 static_cast<unsigned>(done / 1024u), static_cast<unsigned>(total / 1024u), pct);
        panel_text(10, 99, stat);
    }
    const int baseline = view_h() - 4;
    draw_rule(baseline - 13);
    draw_key_hint(8, baseline, 'M', "取消");
    draw_battery();
    st7305_flush();
}

static void init_keys();

static bool run_wifi_portal() {
    if (battery_mv() < 3550) {
        snprintf(g_net_error, sizeof g_net_error, "电量偏低，请先充电");
        return false;
    }
    audio_deinit();
    g_audio_ready = false;
    reset_cancel_watch();
    const bool ok = net::run_portal(draw_net_screen, wifi_cancel_pressed);
    refresh_wifi_summary();
#ifndef WC_NO_AUDIO
    g_audio_ready = audio_init();
    if (g_audio_ready) audio_set(kCarrierPrescale, g_vol_shift);
#endif
    init_keys();
    g_last_key_ms = millis();
    return ok;
}

static bool run_audio_download() {
    g_net_error[0] = '\0';
    if (battery_mv() < 3550) {
        snprintf(g_net_error, sizeof g_net_error, "电量偏低，请先充电");
        return false;
    }
    const int cur = book_current();
    audio_deinit();
    g_audio_ready = false;
    reset_cancel_watch();
    const bool ok = net::download_audio(book_tag(cur), book_lang(cur), static_cast<uint32_t>(book_words(cur)),
                                        draw_net_screen, wifi_cancel_pressed, g_net_error, sizeof g_net_error);
    db_refresh_audio();
#ifndef WC_NO_AUDIO
    g_audio_ready = audio_init();
    if (g_audio_ready) audio_set(kCarrierPrescale, g_vol_shift);
#endif
    init_keys();
    g_last_key_ms = millis();
    return ok;
}

static void handle_key(int pin, bool longp) {
    // 任意按键事件先立刻停播：既支持连刷打断语音，也确保写 Flash 前音频定时器已停。
    audio_mute();
    if (g_page == Page::AudioPrompt) {
        if (!longp && pin == PIN_KEY_DOWN) {
            g_net_error[0] = '\0';
            g_page = Page::Study;
            draw_page();
            return;
        }
        if (!longp && pin == PIN_KEY_MENU) {
            g_net_error[0] = '\0';
            refresh_wifi_summary();
            if (!g_wifi_configured) {
                if (!run_wifi_portal()) {
                    draw_page();
                    return;
                }
            }
            if (run_audio_download()) {
                g_page = Page::Study;
                draw_page();
                maybe_play_current();
                return;
            }
            draw_page();
        }
        return;
    }
    if (g_page == Page::Books) {
        if (pin == PIN_KEY_MENU) {
            if (g_first_book) {
                if (longp) return;
                if (book_select(g_book_cursor)) {
                    study::clear_undo();
                    start_study_round();
                    if (!g_study_error) {
#ifndef WC_DEBUG
                        g_prefs.putInt("book", g_book_cursor);
#endif
                        if (g_book_cursor >= 0 && g_book_cursor < 24)
                            g_book_mastered[g_book_cursor] = count_book_mastered(g_book_cursor);
                        g_first_book = g_book_error = false;
                        if (!book_has_audio(g_book_cursor)) {
                            g_net_error[0] = '\0';
                            refresh_wifi_summary();
                            g_page = Page::AudioPrompt;
                            draw_page();
                            return;
                        }
                        g_page = Page::Study;
                        draw_page();
                        maybe_play_current();
                        return;
                    }
                    g_book_error = true;
                } else g_book_error = true;
            } else if (longp || g_book_cursor == book_current()) {
                if (!study_has_card()) start_study_round();
                g_page = Page::Study;
            } else if (book_select(g_book_cursor)) {
#ifndef WC_DEBUG
                g_prefs.putInt("book", g_book_cursor);
#endif
                study::clear_undo();
                g_revealed = g_study_error = false;
                if (!study_has_card()) start_study_round();
                if (g_book_cursor >= 0 && g_book_cursor < 24)
                    g_book_mastered[g_book_cursor] = count_book_mastered(g_book_cursor);
                if (!book_has_audio(g_book_cursor)) {
                    g_net_error[0] = '\0';
                    refresh_wifi_summary();
                    g_page = Page::AudioPrompt;
                    draw_page();
                    return;
                }
                g_page = Page::Study;
                draw_page();
                maybe_play_current();
                return;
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
        refresh_books_mastered();
        g_page = Page::Books;
        draw_page();
        return;
    }
    if (pin == PIN_KEY_MENU && longp) {        // 长按中键：进入 / 退出设置
        if (g_page == Page::Settings) {
            g_page = Page::Study;
        } else {
            refresh_wifi_summary();
            g_settings_cursor = 0;
            g_page = Page::Settings;
        }
        draw_page();
        return;
    }
    if (g_page == Page::Settings) {
        bool preview_vol = false;
        if (!longp && (pin == PIN_KEY_UP || pin == PIN_KEY_DOWN)) {
            // 上下移动选择行，到头不循环
            g_settings_cursor += pin == PIN_KEY_UP ? -1 : 1;
            if (g_settings_cursor < 0) g_settings_cursor = 0;
            if (g_settings_cursor >= kSettingsRows) g_settings_cursor = kSettingsRows - 1;
        } else if (!longp && pin == PIN_KEY_MENU) {
            // 短按中键确定当前行
            switch (g_settings_cursor) {
                case 0:
                    if (g_audio_ready) {
                        g_autoplay = !g_autoplay;
#ifndef WC_DEBUG
                        g_prefs.putBool("voice_opt_in", g_autoplay);
#endif
                    }
                    break;
                case 1:
                    if (g_audio_ready) {
                        g_vol_shift = g_vol_shift >= 11 ? 8 : g_vol_shift + 1;   // 0 / -6 / -12 / -18 dB
                        audio_set(kCarrierPrescale, g_vol_shift);
#ifndef WC_DEBUG
                        g_prefs.putInt("vol", g_vol_shift);
#endif
                        preview_vol = g_autoplay;
                    }
                    break;
                case 2:
                    run_wifi_portal();   // 打开热点配网
                    refresh_wifi_summary();
                    break;
                default:
                    g_sleep_idx = (g_sleep_idx + 1) % kSleepChoices;
#ifndef WC_DEBUG
                    g_prefs.putInt("sleep_idx", g_sleep_idx);
#endif
                    g_last_key_ms = millis();   // 改完重新计时，避免立刻入睡
                    break;
            }
        }
        draw_page();
        if (preview_vol) maybe_play_current();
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
        if (pin == PIN_KEY_MENU || pin == PIN_KEY_DOWN) {
            start_study_round();
            card_changed = !g_study_error && study_has_card();
        }
    } else if (!longp && pin == PIN_KEY_MENU) {
        if (!g_revealed) g_revealed = true;
        else if (g_examples_ready) {
            examples_get(study::round().cards[0], g_example, sizeof g_example);
            g_example_page = 0;
            g_page = Page::Examples;
        }
    } else if (!longp && !g_revealed && pin == PIN_KEY_UP) {
        // 未揭晓时短按上键：撤销上一次手滑跳过或误评，拉回刚才那个词。
        if (study::can_undo()) {
            g_study_error = !study::undo();
            if (!g_study_error) {
                const int cur = book_current();
                if (cur >= 0 && cur < 24) g_book_mastered[cur] = count_book_mastered(cur);
                g_revealed = false;
                card_changed = study_has_card();
            }
        }
    } else if (!longp && (g_revealed || pin == PIN_KEY_DOWN)) {
        // 未揭晓时，下键是熟词快进；揭晓后才按上下键自评。
        const bool remembered = !g_revealed || pin == PIN_KEY_UP;
        const uint32_t word_id = dict_index(study::round().cards[0]);
        const uint8_t before = study::state(word_id);
        g_study_error = !study::grade(word_id, remembered);
        if (!g_study_error) {
            const uint8_t after = study::state(word_id);
            const int cur = book_current();
            if (cur >= 0 && cur < 24) g_book_mastered[cur] += (after == 1 ? 1 : 0) - (before == 1 ? 1 : 0);
            g_revealed = false;
            // 本轮走完后自动无缝接上下一轮，不再每 5 词停下要求按中键。
            if (!study_has_card()) start_study_round();
            card_changed = !g_study_error && study_has_card();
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
    bool down = false, raw = false, suppress_release = false, long_fired = false;
    uint32_t t0 = 0, t_change = 0;
};
static Key g_keys[] = {Key(PIN_KEY_UP), Key(PIN_KEY_MENU), Key(PIN_KEY_DOWN)};

// 深睡唤醒后，用来唤醒的那颗键此刻仍是按下的（低电平唤醒）。这一下不该算成一次操作，
// 但也不能一直屏蔽：以前把 suppress_release 设成 true 后就再也清不掉——它只在"松开→再按下"
// 时复位，而用户按着键唤醒时 k.down 已经是 true，永远走不到那个分支，结果设备被锁死。
// 改成只屏蔽唤醒后的一小段时间：这段时间内不产生按键事件，之后完全恢复正常。
static constexpr uint32_t WAKE_IGNORE_MS = 300;
static uint32_t g_wake_ignore_until = 0;

static void init_keys() {
    const bool gpio_wake = esp_sleep_get_wakeup_cause() == ESP_SLEEP_WAKEUP_GPIO;
    const uint64_t wake_pins = gpio_wake ? esp_sleep_get_gpio_wakeup_status() : 0;
    const uint32_t now = millis();
    g_wake_ignore_until = wake_pins ? now + WAKE_IGNORE_MS : 0;
    for (auto &k : g_keys) {
        pinMode(k.pin, INPUT_PULLUP);
        k.raw = k.down = digitalRead(k.pin) == LOW;
        // 唤醒瞬间还按着的那颗键：等它松开后再当作一次正常按键处理（不吞掉），
        // 仅抑制"它按下"的这一拍，避免刚唤醒就立刻触发长按/短按。
        k.suppress_release = false;
        k.long_fired = k.down;      // 按着唤醒的键，先不许触发长按，等松手后复位
        k.t0 = now;
        k.t_change = now;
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
    g_sleep_idx = g_prefs.getInt("sleep_idx", 2);
    if (g_sleep_idx < 0 || g_sleep_idx >= kSleepChoices) g_sleep_idx = 2;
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
        if (!study_has_card()) start_study_round();
        const int cur = book_current();
        if (cur >= 0 && cur < 24) g_book_mastered[cur] = count_book_mastered(cur);
        g_page = Page::Study;
    } else {
        g_first_book = true;
        g_book_cursor = book_current();
        refresh_books_mastered();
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
    // 开机、唤醒与复位均保持安静，避免烧录或意外重启突然出声；切到新词或长按下键再朗读。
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
    if (!g_last_key_ms) g_last_key_ms = millis();

    audio_tick();
    const uint32_t now = millis();
    for (auto &k : g_keys) {
        bool raw = digitalRead(k.pin) == LOW;
        if (raw != k.raw) { k.raw = raw; k.t_change = now; }
        // 深睡唤醒后的短暂屏蔽期：这期间只跟踪电平用于消抖，不产生按键事件。
        // 唤醒键松开时把 long_fired 复位，之后按键完全正常。
        if (now < g_wake_ignore_until) { if (!raw) k.long_fired = false; continue; }
        if (now - k.t_change < KEY_DEBOUNCE_MS) continue;   // 消抖
        bool d = k.raw;
        if (!d && !k.down) { k.suppress_release = false; k.long_fired = false; }
        if (d != k.down) {
            k.down = d;
            if (d) {
                k.t0 = now;
                k.long_fired = false;
                g_last_key_ms = now;
                // 按下瞬间立即打断正在播的语音，保证连刷零卡顿。
                if (!k.suppress_release && audio_busy()) audio_mute();
            } else {
                const uint32_t held = now - k.t0;
                g_last_key_ms = now;
                const bool skip = k.suppress_release || k.long_fired;
                k.suppress_release = false;
                k.long_fired = false;
                if (skip) continue;
                // 过短的脉冲（< KEY_MIN_PRESS_MS）视为按键抖动或引脚干扰，丢弃，
                // 避免设备静置时因 GPIO 毛刺自行跳词或重读当前单词。
                if (held < KEY_MIN_PRESS_MS) continue;
                diag_key((uint8_t)(60 + (k.pin == PIN_KEY_UP ? 0 : k.pin == PIN_KEY_MENU ? 1 : 2)));
                handle_key(k.pin, false);
            }
        } else if (d && !k.suppress_release && !k.long_fired && now - k.t0 >= LONG_PRESS_MS) {
            // 按满 500 ms 立即触发长按，不等松手。
            k.long_fired = true;
            g_last_key_ms = now;
            diag_key((uint8_t)(60 + (k.pin == PIN_KEY_UP ? 0 : k.pin == PIN_KEY_MENU ? 1 : 2)));
            handle_key(k.pin, true);
        }
    }
    // handle_key() 可能执行耗时的配网/下载并推进 g_last_key_ms，必须重新取当前时间再判空闲深睡。
    const uint32_t now2 = millis();
    if (!sleep_disabled() && now2 - g_last_key_ms >= idle_sleep_ms() && !audio_busy()) {
        bool settled = true;
        for (const auto &k : g_keys) {
            if (now2 - k.t_change < 20) settled = false;
        }
        if (settled) deep_sleep_now();
    }
    // 只在电量变化达迟滞阈值时刷新界面，不重置按键空闲计时。
    if (refresh_battery()) draw_page();
    st7305_tick();
    delay(8);
}
#endif
