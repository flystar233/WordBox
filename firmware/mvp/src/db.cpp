// 词库 + 读音包的读取：分区按需读，索引拷进 RAM（不用 mmap）
#include "db.h"
#include <string.h>
#include <stdlib.h>
#include <esp_partition.h>

static const esp_partition_t *g_dbpart = nullptr, *g_pkpart = nullptr;
static uint32_t *g_ix = nullptr, *g_pix = nullptr;   // 索引
static uint32_t g_data0 = 0, g_pdata0 = 0;
static int g_n = 0, g_pn = 0;
static uint32_t g_crc = 0, g_pcrc = 0;
static int g_skip = 0;
static uint8_t g_buf[2048];

static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool db_open() {
    g_dbpart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "words");
    if (!g_dbpart) return false;
    if (esp_partition_read(g_dbpart, 0, g_buf, 20) != ESP_OK) return false;
    if (memcmp(g_buf, "WCDB", 4) != 0) return false;
    const uint32_t count = rd32(g_buf + 8);
    if (g_dbpart->size < 24 || !count || count > (g_dbpart->size - 24) / 4) return false;
    g_n = (int)count;
    g_crc = rd32(g_buf + 12);
    g_data0 = 20 + 4 * (g_n + 1);
    g_ix = (uint32_t *)malloc(4 * (g_n + 1));
    if (!g_ix) return false;
    if (esp_partition_read(g_dbpart, 20, g_ix, 4 * (g_n + 1)) != ESP_OK) return false;
    return true;
}

bool pack_open() {
    g_pkpart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x41, "audio");
    if (!g_pkpart) return false;
    if (esp_partition_read(g_pkpart, 0, g_buf, 20) != ESP_OK) return false;
    if (memcmp(g_buf, "WCAU", 4) != 0) return false;
    g_skip = rd16(g_buf + 10);
    const uint32_t count = rd32(g_buf + 12);
    if (g_pkpart->size < 24 || !count || count > (g_pkpart->size - 24) / 4) return false;
    g_pn = (int)count;
    g_pcrc = rd32(g_buf + 16);
    g_pdata0 = 20 + 4 * (g_pn + 1);
    g_pix = (uint32_t *)malloc(4 * (g_pn + 1));
    if (!g_pix) return false;
    if (esp_partition_read(g_pkpart, 20, g_pix, 4 * (g_pn + 1)) != ESP_OK) return false;
    return true;
}

int db_count() { return g_n; }
int pack_count() { return g_pn; }
int pack_skip() { return g_skip; }
uint32_t db_crc() { return g_crc; }
uint32_t pack_crc() { return g_pcrc; }

// 词库里的字符串是 [长度][字节]，没有结尾 0；这里拷一份补上 0（三条都用静态区，不用释放）
static char s_w[128], s_ph[128], s_cn[512];

bool db_get(int i, const char **w, const char **ph, const char **cn) {
    if (!g_dbpart || i < 0 || i >= g_n) return false;
    const uint32_t off = g_ix[i], limit = g_ix[i + 1];
    if (limit < off || limit > g_dbpart->size - g_data0) return false;
    const uint32_t len = limit - off;
    if (len > sizeof g_buf) return false;
    if (esp_partition_read(g_dbpart, g_data0 + off, g_buf, len) != ESP_OK) return false;
    uint8_t *p = g_buf, *end = g_buf + len;
    struct { char *dst; int cap; } f[3] = {{s_w, sizeof s_w}, {s_ph, sizeof s_ph}, {s_cn, sizeof s_cn}};
    const char **out[3] = {w, ph, cn};
    for (int k = 0; k < 3; k++) {
        if (p == end) return false;
        const int bytes = *p++;
        if (bytes > end - p) return false;
        const int n = bytes < f[k].cap ? bytes : f[k].cap - 1;
        memcpy(f[k].dst, p, n);
        f[k].dst[n] = 0;
        p += bytes;
        *out[k] = f[k].dst;
    }
    return true;
}

static const esp_partition_t *g_examples = nullptr;

bool examples_open() {
    uint8_t head[20];
    const auto *p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x43, "examples");
    if (!p || esp_partition_read(p, 0, head, sizeof head) != ESP_OK ||
        memcmp(head, "WCEX", 4) != 0 || head[4] != 1 ||
        rd32(head + 8) != (uint32_t)g_n || rd32(head + 12) != g_crc || g_data0 > p->size) return false;
    g_examples = p;
    return true;
}

bool examples_get(int i, char *out, uint32_t capacity) {
    if (!capacity) return false;
    out[0] = 0;
    if (!g_examples || i < 0 || i >= g_n) return false;
    uint8_t pair[8];
    if (esp_partition_read(g_examples, 20 + 4 * i, pair, sizeof pair) != ESP_OK) return false;
    const uint32_t off = rd32(pair), end = rd32(pair + 4);
    if (end <= off || end > g_examples->size - g_data0 || end - off >= capacity) return false;
    if (esp_partition_read(g_examples, g_data0 + off, out, end - off) != ESP_OK) { out[0] = 0; return false; }
    out[end - off] = 0;
    return true;
}

// 0 表示没有读音，-1 表示索引、读取或帧结构有误。
static int load_word(int i) {
    if (!g_pkpart || !g_pix || i < 0 || i >= g_pn) return -1;
    const uint32_t off = g_pix[i], end = g_pix[i + 1];
    if (end < off || end > g_pkpart->size - g_pdata0) return -1;
    const uint32_t len = end - off;
    if (len > sizeof g_buf) return -1;
    if (len && esp_partition_read(g_pkpart, g_pdata0 + off, g_buf, len) != ESP_OK) return -1;
    return (int)len;
}

int pack_frames(int i) {
    const int total = load_word(i);
    if (total <= 0) return total;
    int n = 0;
    for (int j = 0; j < total; n++) {
        const int bytes = g_buf[j++];
        if (!bytes || bytes > total - j) return -1;
        j += bytes;
    }
    return n;
}

bool pack_frame(int i, int k, const uint8_t **data, int *len) {
    const int total = load_word(i);
    if (total <= 0 || k < 0) return false;
    for (int j = 0; j < total; k--) {
        const int bytes = g_buf[j++];
        if (!bytes || bytes > total - j) return false;
        if (k == 0) { *data = g_buf + j; *len = bytes; return true; }
        j += bytes;
    }
    return false;
}
