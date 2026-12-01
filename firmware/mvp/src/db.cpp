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
    g_n = (int)rd32(g_buf + 8);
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
    g_pn = (int)rd32(g_buf + 12);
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
    uint32_t off = g_ix[i], len = g_ix[i + 1] - off;
    if (len > sizeof g_buf) return false;
    if (esp_partition_read(g_dbpart, g_data0 + off, g_buf, len) != ESP_OK) return false;
    uint8_t *p = g_buf, *end = g_buf + len;
    struct { char *dst; int cap; } f[3] = {{s_w, sizeof s_w}, {s_ph, sizeof s_ph}, {s_cn, sizeof s_cn}};
    const char **out[3] = {w, ph, cn};
    for (int k = 0; k < 3; k++) {
        int n = 0;
        if (p < end) { n = *p++; }
        if (p + n > end) n = (int)(end - p);
        if (n > f[k].cap - 1) n = f[k].cap - 1;
        memcpy(f[k].dst, p, n);
        f[k].dst[n] = 0;
        p += n;
        *out[k] = f[k].dst;
    }
    return true;
}

int pack_frames(int i) {
    if (!g_pkpart || i < 0 || i >= g_pn) return 0;
    uint32_t off = g_pix[i], len = g_pix[i + 1] - off;
    if (len > sizeof g_buf) return 0;
    if (esp_partition_read(g_pkpart, g_pdata0 + off, g_buf, len) != ESP_OK) return 0;
    int n = 0;
    for (uint32_t j = 0; j < len; j += 1 + g_buf[j]) n++;
    return n;
}

// 把第 i 个词的全部包读进 g_buf，返回数据区起点（在 g_buf 里）
static int load_word(int i) {
    if (!g_pkpart || i < 0 || i >= g_pn) return -1;
    uint32_t off = g_pix[i], len = g_pix[i + 1] - off;
    if (len > sizeof g_buf) return -1;
    if (esp_partition_read(g_pkpart, g_pdata0 + off, g_buf, len) != ESP_OK) return -1;
    return (int)len;
}

bool pack_frame(int i, int k, const uint8_t **data, int *len) {
    int total = load_word(i);
    if (total < 0) return false;
    int n = 0;
    for (int j = 0; j < total; j += 1 + g_buf[j]) {
        if (n == k) { *data = g_buf + j + 1; *len = g_buf[j]; return true; }
        n++;
    }
    return false;
}
