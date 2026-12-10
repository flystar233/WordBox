#include "db.h"
#include "basic_words.h"
#include <string.h>
#include <stdlib.h>
#include <esp_partition.h>
#include <esp32c3/rom/miniz.h>

static const esp_partition_t *g_dict = nullptr, *g_books = nullptr, *g_ex = nullptr, *g_audio = nullptr;
static uint32_t g_data0 = 0;
static int g_n = 0;
static uint32_t g_crc = 0;
static uint8_t g_buf[4096];
// Two bits per word: unknown, checked, or on the basic-word list.
static uint8_t *g_basic_cache = nullptr;

// 书目录
static constexpr int kMaxBooks = 24;
struct Book {
    char tag[8];
    char name[25];
    uint8_t lang;
    bool has_audio;
    uint32_t count;
    uint32_t off;      // 词号数组在 books 分区里的偏移
};
static Book g_bk[kMaxBooks];
static int g_nbooks = 0, g_cur = -1;

// 读音包（索引按需从 Flash 读，不常驻 RAM）
static uint32_t g_pack_base = 0, g_pack_len = 0;
static int g_pn = 0;
static uint16_t g_skip = 0;
static uint32_t g_pcrc = 0;
static bool g_pack_ok = false;
static int g_pack_cached_idx = -1;
static int g_pack_cached_len = -1;

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void scan_audio_catalog() {
    for (int i = 0; i < g_nbooks; ++i) g_bk[i].has_audio = false;
    if (!g_audio) return;
    uint8_t h[16];
    if (esp_partition_read(g_audio, 0, h, 16) != ESP_OK || memcmp(h, "WCAD", 4) != 0) return;
    const int na = h[5];
    if (16u + 24u * (uint32_t)na > g_audio->size) return;
    for (int k = 0; k < na; ++k) {
        uint8_t r[24];
        if (esp_partition_read(g_audio, 16 + 24 * k, r, 24) != ESP_OK) break;
        char t[8] = {0};
        memcpy(t, r, 7);
        const uint32_t wcnt = rd32(r + 16);
        for (int i = 0; i < g_nbooks; ++i) {
            if (strcmp(g_bk[i].tag, t) == 0 && g_bk[i].count == wcnt) g_bk[i].has_audio = true;
        }
    }
}

bool db_open() {
    free(g_basic_cache);
    g_basic_cache = nullptr;
    g_dict = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "dict");
    g_books = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x41, "books");
    g_ex = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x43, "examples");
    g_audio = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x44, "audio");
    g_cur = -1;
    g_nbooks = 0;
    g_n = 0;
    g_pack_ok = false;
    g_pack_cached_idx = -1;
    g_pack_cached_len = -1;
    if (!g_dict || !g_books) return false;

    if (esp_partition_read(g_dict, 0, g_buf, 20) != ESP_OK || memcmp(g_buf, "WCDT", 4) != 0) return false;
    const uint32_t count = rd32(g_buf + 8);
    if (!count || g_dict->size <= 24 || count > (g_dict->size - 24) / 4) return false;
    g_n = (int)count;
    g_crc = rd32(g_buf + 12);
    g_data0 = 20 + 4 * (count + 1);

    // 书目录
    if (esp_partition_read(g_books, 0, g_buf, 16) != ESP_OK || memcmp(g_buf, "WCKB", 4) != 0) return false;
    const int nbooks = rd16(g_buf + 6);
    if (nbooks <= 0 || nbooks > kMaxBooks) return false;
    uint32_t arr = 16 + 40 * (uint32_t)nbooks;
    if (arr > g_books->size) return false;
    uint8_t rec[40];
    for (int i = 0; i < nbooks; i++) {
        if (esp_partition_read(g_books, 16 + 40 * i, rec, 40) != ESP_OK) return false;
        memcpy(g_bk[i].tag, rec, 8);
        g_bk[i].tag[7] = 0;
        memcpy(g_bk[i].name, rec + 8, 24);
        g_bk[i].name[24] = 0;
        g_bk[i].lang = rec[32];
        g_bk[i].has_audio = false;
        g_bk[i].count = rd32(rec + 36);
        g_bk[i].off = arr;
        if (g_bk[i].count > (g_books->size - arr) / sizeof(uint32_t)) return false;
        arr += 4 * g_bk[i].count;
    }
    g_nbooks = nbooks;
    scan_audio_catalog();
    return book_select(0);
}

int books_count() { return g_nbooks; }
const char *book_tag(int i) { return (i >= 0 && i < g_nbooks) ? g_bk[i].tag : ""; }
const char *book_name(int i) { return (i >= 0 && i < g_nbooks) ? g_bk[i].name : ""; }
int book_words(int i) { return (i >= 0 && i < g_nbooks) ? (int)g_bk[i].count : 0; }
uint8_t book_lang(int i) { return (i >= 0 && i < g_nbooks) ? g_bk[i].lang : 0; }
bool book_has_audio(int i) { return (i >= 0 && i < g_nbooks) ? g_bk[i].has_audio : false; }
int book_current() { return g_cur >= 0 ? g_cur : 0; }

// 找当前书对应的读音包：读音分区开头是目录，每条 24 字节：tag8 | off u32 | len u32 | words u32 | rsv
static void open_pack_for(const char *tag, uint32_t expected_words) {
    g_pack_ok = false;
    g_pn = 0;
    g_skip = 0;
    g_pcrc = 0;
    g_pack_cached_idx = -1;
    g_pack_cached_len = -1;
    if (!g_audio) return;
    uint8_t h[16];
    if (esp_partition_read(g_audio, 0, h, 16) != ESP_OK || memcmp(h, "WCAD", 4) != 0) return;
    const int n = h[5];
    if (16u + 24u * (uint32_t)n > g_audio->size) return;
    for (int i = 0; i < n; i++) {
        uint8_t r[24];
        if (esp_partition_read(g_audio, 16 + 24 * i, r, 24) != ESP_OK) return;
        char t[8] = {0};
        memcpy(t, r, 7);
        if (strcmp(t, tag) != 0) continue;
        const uint32_t off = rd32(r + 8), len = rd32(r + 12);
        if (off > g_audio->size || len > g_audio->size - off || len < 24) return;
        uint8_t ph[20];
        if (esp_partition_read(g_audio, off, ph, 20) != ESP_OK || memcmp(ph, "WCAU", 4) != 0) return;
        const uint32_t count = rd32(ph + 12);
        if (count != expected_words || count >= (len - 20) / 4) return;
        g_skip = rd16(ph + 10);
        g_pn = static_cast<int>(count);
        g_pcrc = rd32(ph + 16);
        g_pack_base = off;
        g_pack_len = len;
        g_pack_ok = true;
        return;
    }
}

bool book_select(int i) {
    if (i < 0 || i >= g_nbooks || !g_books) return false;
    if (i == g_cur) return true;
    const auto &book = g_bk[i];
    if (!book.count || book.off > g_books->size ||
        book.count > (g_books->size - book.off) / sizeof(uint32_t)) return false;
    uint32_t chunk[128];
    for (uint32_t pos = 0; pos < book.count;) {
        const uint32_t n = book.count - pos < 128 ? book.count - pos : 128;
        if (esp_partition_read(g_books, book.off + pos * sizeof(uint32_t), chunk, n * sizeof(uint32_t)) != ESP_OK)
            return false;
        for (uint32_t j = 0; j < n; ++j) {
            if (chunk[j] >= static_cast<uint32_t>(g_n)) return false;
        }
        pos += n;
    }
    g_cur = i;
    open_pack_for(book.tag, book.count);
    return true;
}

void db_refresh_audio() {
    scan_audio_catalog();
    if (g_cur >= 0 && g_cur < g_nbooks) {
        open_pack_for(g_bk[g_cur].tag, g_bk[g_cur].count);
    }
}

int db_count() { return (g_cur >= 0 && g_cur < g_nbooks) ? (int)g_bk[g_cur].count : 0; }
uint32_t db_crc() { return g_crc; }
int pack_count() { return g_pn; }
int pack_skip() { return g_skip; }
uint32_t pack_crc() { return g_pcrc; }
bool pack_ready() { return g_pack_ok; }

unsigned dict_count() { return g_n > 0 ? static_cast<unsigned>(g_n) : 0; }

int book_read_words_for(int book, int start, uint32_t *out, int count) {
    if (!g_books || !out || count <= 0 || book < 0 || book >= g_nbooks) return 0;
    const int total = (int)g_bk[book].count;
    if (start < 0 || start >= total) return 0;
    const int n = (total - start) < count ? (total - start) : count;
    if (esp_partition_read(g_books, g_bk[book].off + (uint32_t)start * sizeof(uint32_t),
                           out, (size_t)n * sizeof(uint32_t)) != ESP_OK) return 0;
    return n;
}

int book_read_words(int start, uint32_t *out, int count) {
    return book_read_words_for(g_cur, start, out, count);
}

uint32_t dict_index(int i) {
    uint32_t d = 0xFFFFFFFFu;
    if (book_read_words(i, &d, 1) != 1) return 0xFFFFFFFFu;
    return d < (uint32_t)g_n ? d : 0xFFFFFFFFu;
}

static char s_w[128], s_ph[128], s_cn[512];

bool dict_is_basic_english(uint32_t word) {
    if (!g_dict || word >= static_cast<uint32_t>(g_n)) return false;
    if (!g_basic_cache) g_basic_cache = static_cast<uint8_t *>(calloc((g_n + 3) / 4, 1));
    const unsigned shift = (word % 4) * 2;
    if (g_basic_cache) {
        const unsigned cached = (g_basic_cache[word / 4] >> shift) & 3u;
        if (cached) return cached == 2;
    }

    uint32_t bounds[2];
    if (esp_partition_read(g_dict, 20 + 4 * word, bounds, sizeof bounds) != ESP_OK ||
        g_data0 > g_dict->size || bounds[1] <= bounds[0] ||
        bounds[1] > g_dict->size - g_data0) return false;
    char head[basic_words::max_length + 1];
    const size_t span = bounds[1] - bounds[0];
    const size_t len = span < sizeof head ? span : sizeof head;
    if (esp_partition_read(g_dict, g_data0 + bounds[0], head, len) != ESP_OK) return false;
    const unsigned n = static_cast<uint8_t>(head[0]);
    bool basic = false;
    if (n && n < len) {
        memmove(head, head + 1, n);
        head[n] = '\0';
        basic = basic_words::contains(head);
    }
    if (g_basic_cache) g_basic_cache[word / 4] |= (basic ? 2u : 1u) << shift;
    return basic;
}

bool db_get(int i, const char **w, const char **ph, const char **cn) {
    const uint32_t d = dict_index(i);
    if (!g_dict || d == 0xFFFFFFFFu) return false;
    uint32_t bounds[2];
    if (esp_partition_read(g_dict, 20 + 4 * d, bounds, sizeof bounds) != ESP_OK) return false;
    const uint32_t off = bounds[0], next_off = bounds[1];
    if (next_off < off) return false;
    const uint32_t len = next_off - off;
    if (len > sizeof g_buf || g_data0 + off > g_dict->size || len > g_dict->size - (g_data0 + off)) return false;
    g_pack_cached_idx = -1;
    g_pack_cached_len = -1;
    if (esp_partition_read(g_dict, g_data0 + off, g_buf, len) != ESP_OK) return false;
    uint8_t *p = g_buf, *end = g_buf + len;
    struct { char *dst; int cap; } f[3] = {{s_w, sizeof s_w}, {s_ph, sizeof s_ph}, {s_cn, sizeof s_cn}};
    const char **out[3] = {w, ph, cn};
    for (int k = 0; k < 3; k++) {
        int raw = 0;
        if (p < end) raw = *p++;
        if (p + raw > end) raw = (int)(end - p);
        const int copy = raw > f[k].cap - 1 ? f[k].cap - 1 : raw;
        memcpy(f[k].dst, p, copy);
        f[k].dst[copy] = 0;
        p += raw;
        *out[k] = f[k].dst;
    }
    return true;
}

// 读音包的包数据：第 i 个词的包区在 [off[i], off[i+1])，每包前面 1 字节长度
static int load_pack_word(int i) {
    if (!g_pack_ok || !g_audio || i < 0 || i >= g_pn) return -1;
    if (i == g_pack_cached_idx && g_pack_cached_len >= 0) return g_pack_cached_len;
    uint32_t bounds[2];
    if (esp_partition_read(g_audio, g_pack_base + 20 + 4 * (uint32_t)i, bounds, sizeof bounds) != ESP_OK) return -1;
    const uint32_t off = bounds[0], next_off = bounds[1];
    if (next_off < off) return -1;
    const uint32_t len = next_off - off;
    if (len > sizeof g_buf) return -1;
    const uint32_t header = 20 + 4 * (uint32_t)(g_pn + 1);
    if (off > g_pack_len - header || len > g_pack_len - header - off) return -1;
    if (esp_partition_read(g_audio, g_pack_base + header + off, g_buf, len) != ESP_OK) return -1;
    g_pack_cached_idx = i;
    g_pack_cached_len = (int)len;
    return (int)len;
}

int pack_frames(int i) {
    const int total = load_pack_word(i);
    if (total < 0) return 0;
    int n = 0;
    for (int j = 0; j < total;) {
        const int pkt = g_buf[j];
        if (j + 1 + pkt > total) return 0;
        j += 1 + pkt;
        n++;
    }
    return n;
}

bool pack_frame(int i, int k, const uint8_t **data, int *len) {
    const int total = load_pack_word(i);
    if (total < 0 || k < 0) return false;
    int n = 0;
    for (int j = 0; j < total;) {
        const int pkt = g_buf[j];
        if (j + 1 + pkt > total) return false;
        if (n == k) { *data = g_buf + j + 1; *len = pkt; return true; }
        j += 1 + pkt;
        n++;
    }
    return false;
}

namespace {
constexpr uint32_t EX_HEADER = 24, EX_ENTRY = 6, EX_RAW_MAX = 8192, EX_PACKED_MAX = EX_RAW_MAX + 64;
uint32_t ex_blocks = 0, ex_index = 0, ex_data = 0, ex_end = 0;
}

bool examples_open() {
    ex_blocks = 0;
    uint8_t h[EX_HEADER];
    if (!g_ex || esp_partition_read(g_ex, 0, h, sizeof h) != ESP_OK ||
        memcmp(h, "WCEX", 4) != 0 || rd32(h + 4) != 2 || rd32(h + 8) != uint32_t(g_n) ||
        rd32(h + 12) != g_crc) return false;
    const uint32_t blocks = rd32(h + 16), end = rd32(h + 20);
    if (!blocks || blocks > 0xFFFF || end > g_ex->size || end < EX_HEADER ||
        uint32_t(g_n) > (end - EX_HEADER) / EX_ENTRY) return false;
    const uint32_t index = EX_HEADER + EX_ENTRY * uint32_t(g_n);
    if (blocks + 1 > (end - index) / 4) return false;
    ex_index = index;
    ex_data = index + 4 * (blocks + 1);
    ex_end = end;
    ex_blocks = blocks;
    return true;
}

bool examples_get(int i, char *out, uint32_t capacity) {
    if (!out || !capacity) return false;
    out[0] = '\0';
    const uint32_t word = dict_index(i);
    uint8_t entry[EX_ENTRY], bounds[8];
    if (!ex_blocks || word == 0xFFFFFFFFu ||
        esp_partition_read(g_ex, EX_HEADER + word * EX_ENTRY, entry, sizeof entry) != ESP_OK) return false;
    const uint32_t block = rd16(entry), offset = rd16(entry + 2), len = rd16(entry + 4);
    if (!len || len >= capacity || offset + len > EX_RAW_MAX || block >= ex_blocks ||
        esp_partition_read(g_ex, ex_index + block * 4, bounds, sizeof bounds) != ESP_OK) return false;
    const uint32_t start = rd32(bounds), end = rd32(bounds + 4);
    if (start < ex_data || end > ex_end || end <= start || end - start > EX_PACKED_MAX) return false;
    const uint32_t packed = end - start;
    auto *scratch = static_cast<uint8_t *>(malloc(EX_RAW_MAX + packed));
    if (!scratch) return false;
    uint8_t *input = scratch + EX_RAW_MAX;
    const size_t size = esp_partition_read(g_ex, start, input, packed) == ESP_OK
        ? tinfl_decompress_mem_to_mem(scratch, EX_RAW_MAX, input, packed, TINFL_FLAG_PARSE_ZLIB_HEADER)
        : TINFL_DECOMPRESS_MEM_TO_MEM_FAILED;
    const bool ok = size <= EX_RAW_MAX && offset + len <= size;
    if (ok) {
        memcpy(out, scratch + offset, len);
        out[len] = '\0';
    }
    free(scratch);
    return ok;
}
