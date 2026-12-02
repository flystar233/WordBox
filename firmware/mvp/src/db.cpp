#include "db.h"
#include <string.h>
#include <stdlib.h>
#include <esp_partition.h>

static const esp_partition_t *g_dict = nullptr, *g_books = nullptr, *g_ex = nullptr;
static uint32_t *g_ix = nullptr;          // 词典索引 (n+1)
static uint32_t g_data0 = 0;
static int g_n = 0;
static uint32_t g_crc = 0;
static uint8_t g_buf[2048];

// 书目录
static constexpr int kMaxBooks = 24;
struct Book {
    char tag[8];
    char name[16];
    uint8_t lang;
    uint32_t count;
    uint32_t off;      // 词号数组在 books 分区里的偏移
};
static Book g_bk[kMaxBooks];
static int g_nbooks = 0, g_cur = 0;
static uint32_t *g_words = nullptr;       // 当前书的词号数组（拷进 RAM）

// 读音包
static uint32_t g_pack_base = 0, g_pack_len = 0;
static uint32_t *g_pix = nullptr;
static int g_pn = 0;
static uint8_t g_skip = 0;
static uint32_t g_pcrc = 0;
static bool g_pack_ok = false;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool db_open() {
    g_dict = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "dict");
    g_books = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x41, "books");
    g_ex = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x43, "examples");
    if (!g_dict || !g_books) return false;

    if (esp_partition_read(g_dict, 0, g_buf, 20) != ESP_OK || memcmp(g_buf, "WCDT", 4) != 0) return false;
    g_n = (int)rd32(g_buf + 8);
    g_crc = rd32(g_buf + 12);
    g_data0 = 20 + 4 * (g_n + 1);
    g_ix = (uint32_t *)malloc(4 * (g_n + 1));
    if (!g_ix) return false;
    if (esp_partition_read(g_dict, 20, g_ix, 4 * (g_n + 1)) != ESP_OK) return false;

    // 书目录
    if (esp_partition_read(g_books, 0, g_buf, 16) != ESP_OK || memcmp(g_buf, "WCKB", 4) != 0) return false;
    g_nbooks = rd16(g_buf + 6);
    if (g_nbooks <= 0 || g_nbooks > kMaxBooks) return false;
    uint8_t rec[40];
    if (esp_partition_read(g_books, 16, rec, 40) != ESP_OK) return false;   // 只为确认能读
    uint32_t arr = 16 + 40 * (uint32_t)g_nbooks;
    for (int i = 0; i < g_nbooks; i++) {
        if (esp_partition_read(g_books, 16 + 40 * i, rec, 40) != ESP_OK) return false;
        memcpy(g_bk[i].tag, rec, 8);
        g_bk[i].tag[7] = 0;
        memcpy(g_bk[i].name, rec + 8, 16);
        g_bk[i].name[15] = 0;
        g_bk[i].lang = rec[32];
        g_bk[i].count = rd32(rec + 36);
        g_bk[i].off = arr;
        arr += 4 * g_bk[i].count;
    }
    return book_select(0);
}

int books_count() { return g_nbooks; }
const char *book_tag(int i) { return (i >= 0 && i < g_nbooks) ? g_bk[i].tag : ""; }
const char *book_name(int i) { return (i >= 0 && i < g_nbooks) ? g_bk[i].name : ""; }
int book_words(int i) { return (i >= 0 && i < g_nbooks) ? (int)g_bk[i].count : 0; }
int book_current() { return g_cur; }

// 找当前书对应的读音包：读音分区开头是目录，每条 24 字节：tag8 | off u32 | len u32 | words u32 | rsv
static void open_pack_for(const char *tag) {
    g_pack_ok = false;
    free(g_pix);
    g_pix = nullptr;
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x44, "audio");
    if (!p) return;
    uint8_t h[16];
    if (esp_partition_read(p, 0, h, 16) != ESP_OK || memcmp(h, "WCAD", 4) != 0) return;
    int n = h[5];
    for (int i = 0; i < n; i++) {
        uint8_t r[24];
        if (esp_partition_read(p, 16 + 24 * i, r, 24) != ESP_OK) return;
        char t[8] = {0};
        memcpy(t, r, 7);
        if (strcmp(t, tag) != 0) continue;
        uint32_t off = rd32(r + 8), len = rd32(r + 12);
        uint8_t ph[20];
        if (esp_partition_read(p, off, ph, 20) != ESP_OK || memcmp(ph, "WCAU", 4) != 0) return;
        g_skip = ph[10];
        g_pn = (int)rd32(ph + 12);
        g_pcrc = rd32(ph + 16);
        g_pack_base = off;
        g_pack_len = len;
        g_pix = (uint32_t *)malloc(4 * (g_pn + 1));
        if (!g_pix) return;
        if (esp_partition_read(p, off + 20, g_pix, 4 * (g_pn + 1)) != ESP_OK) { free(g_pix); g_pix = nullptr; return; }
        g_pack_ok = true;
        return;
    }
}

bool book_select(int i) {
    if (i < 0 || i >= g_nbooks) return false;
    free(g_words);
    g_words = (uint32_t *)malloc(4 * g_bk[i].count);
    if (!g_words) return false;
    if (esp_partition_read(g_books, g_bk[i].off, g_words, 4 * g_bk[i].count) != ESP_OK) return false;
    g_cur = i;
    open_pack_for(g_bk[i].tag);
    return true;
}

int db_count() { return (g_cur >= 0 && g_cur < g_nbooks) ? (int)g_bk[g_cur].count : 0; }
uint32_t db_crc() { return g_crc; }
int pack_count() { return g_pn; }
int pack_skip() { return g_skip; }
uint32_t pack_crc() { return g_pcrc; }
bool pack_ready() { return g_pack_ok; }

static inline uint32_t dict_index(int i) {
    if (!g_words || i < 0 || i >= db_count()) return 0xFFFFFFFFu;
    uint32_t d = g_words[i];
    return d < (uint32_t)g_n ? d : 0xFFFFFFFFu;
}

static char s_w[128], s_ph[128], s_cn[512];

bool db_get(int i, const char **w, const char **ph, const char **cn) {
    uint32_t d = dict_index(i);
    if (d == 0xFFFFFFFFu) return false;
    uint32_t off = g_ix[d], len = g_ix[d + 1] - off;
    if (len > sizeof g_buf) return false;
    if (esp_partition_read(g_dict, g_data0 + off, g_buf, len) != ESP_OK) return false;
    uint8_t *p = g_buf, *end = g_buf + len;
    struct { char *dst; int cap; } f[3] = {{s_w, sizeof s_w}, {s_ph, sizeof s_ph}, {s_cn, sizeof s_cn}};
    const char **out[3] = {w, ph, cn};
    for (int k = 0; k < 3; k++) {
        int n = 0;
        if (p < end) n = *p++;
        if (p + n > end) n = (int)(end - p);
        if (n > f[k].cap - 1) n = f[k].cap - 1;
        memcpy(f[k].dst, p, n);
        f[k].dst[n] = 0;
        p += n;
        *out[k] = f[k].dst;
    }
    return true;
}

// 读音包的包数据：第 i 个词的包区在 [off[i], off[i+1])，每包前面 1 字节长度
static int load_pack_word(int i) {
    if (!g_pack_ok || !g_pix || i < 0 || i >= g_pn) return -1;
    uint32_t off = g_pix[i], len = g_pix[i + 1] - off;
    if (len > sizeof g_buf) return -1;
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x44, "audio");
    if (!p) return -1;
    if (esp_partition_read(p, g_pack_base + 20 + 4 * (g_pn + 1) + off, g_buf, len) != ESP_OK) return -1;
    return (int)len;
}

int pack_frames(int i) {
    int total = load_pack_word(i);
    if (total < 0) return 0;
    int n = 0;
    for (int j = 0; j < total; j += 1 + g_buf[j]) n++;
    return n;
}

bool pack_frame(int i, int k, const uint8_t **data, int *len) {
    int total = load_pack_word(i);
    if (total < 0) return false;
    int n = 0;
    for (int j = 0; j < total; j += 1 + g_buf[j]) {
        if (n == k) { *data = g_buf + j + 1; *len = g_buf[j]; return true; }
        n++;
    }
    return false;
}

bool examples_open() {
    if (!g_ex) return false;
    uint8_t h[4];
    if (esp_partition_read(g_ex, 0, h, 4) != ESP_OK) return false;
    return memcmp(h, "WCEX", 4) == 0;
}

// 例句分区（'WCEX'，只有有例句的书才有）：头 20B + 索引 + 条目
bool examples_get(int i, char *out, uint32_t capacity) {
    if (!g_ex || !out || capacity == 0) return false;
    if (strcmp(book_tag(g_cur), "cet4") != 0) return false;   // 目前只有四级有例句
    uint8_t h[20];
    if (esp_partition_read(g_ex, 0, h, 20) != ESP_OK || memcmp(h, "WCEX", 4) != 0) return false;
    int n = (int)rd32(h + 8);
    if (i < 0 || i >= n) return false;
    uint32_t off0 = 0, off1 = 0;
    if (esp_partition_read(g_ex, 20 + 4 * i, &off0, 4) != ESP_OK) return false;
    if (esp_partition_read(g_ex, 20 + 4 * (i + 1), &off1, 4) != ESP_OK) return false;
    uint32_t len = off1 - off0;
    if (len == 0 || len >= capacity) return false;
    if (esp_partition_read(g_ex, 20 + 4 * (n + 1) + off0, out, len) != ESP_OK) return false;
    out[len] = 0;
    return true;
}
