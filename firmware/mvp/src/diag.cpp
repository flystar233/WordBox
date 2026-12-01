#include "diag.h"
#include <esp_partition.h>
#include <esp_system.h>
#include <string.h>
#include "audio.h"

// progress 分区（0x42）的前 16 字节当诊断块：
//   [0..3]  'WCST'
//   [4]     本次复位原因（esp_reset_reason_t）
//   [5]     最后到达的阶段（0=刚启动，1=开功放，2=解完，3=播完）
//   [6..7]  保留
//   [8..11] 播过多少次
static const esp_partition_t *g_p = nullptr;
static uint8_t g_blk[16];
static int g_seq = 0;   // 阶段日志写到 16+g_seq，每个阶段 1 字节

static uint32_t rd32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void flush_block() {
    if (!g_p) return;
    audio_lock();
    esp_partition_write(g_p, 0, g_blk, 12);   // 12~15 留给 diag_audio（NOR 不能把 0 改 1）
    audio_unlock();
}

void diag_audio(uint8_t prescale, uint8_t shift) {
    if (!g_p) return;
    uint8_t v[2] = {prescale, shift};
    audio_lock();
    esp_partition_write(g_p, 12, v, 2);
    audio_unlock();
}

void diag_boot() {
#ifdef WC_DEBUG
    return;   // 调试版（USB CDC）不写 flash：SOF 钩子会在 flash 擦写时崩
#endif
    g_p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x42, "progress");
    if (!g_p) return;
    // 先读旧块（上次的阶段和计数），擦掉后重写
    memset(g_blk, 0, sizeof g_blk);
    esp_partition_read(g_p, 0, g_blk, sizeof g_blk);
    uint32_t plays = 0;
    if (memcmp(g_blk, "WCST", 4) == 0) plays = rd32(g_blk + 8);
    memset(g_blk, 0, sizeof g_blk);
    esp_partition_erase_range(g_p, 0, 4096);
    memcpy(g_blk, "WCST", 4);
    g_blk[4] = (uint8_t)esp_reset_reason();
    g_blk[5] = 0;
    g_blk[8] = (uint8_t)plays;
    g_blk[9] = (uint8_t)(plays >> 8);
    g_blk[10] = (uint8_t)(plays >> 16);
    g_blk[11] = (uint8_t)(plays >> 24);
    flush_block();
}

void diag_report(uint32_t a, uint32_t b) {
    if (!g_p) return;
    audio_lock();
    esp_partition_write(g_p, 24, &a, 4);
    esp_partition_write(g_p, 28, &b, 4);
    audio_unlock();
}

void diag_stage(uint8_t s) {
    if (!g_p) return;
    g_blk[5] = s;              // 也记在固定位置（只能清零，仅作参考）
    audio_lock();
    esp_partition_write(g_p, 16 + g_seq, &s, 1);
    g_seq++;
    audio_unlock();
    if (s >= 3) {                       // 播完一次，计数 +1
        uint32_t plays = rd32(g_blk + 8) + 1;
        g_blk[8] = (uint8_t)plays;
        g_blk[9] = (uint8_t)(plays >> 8);
        g_blk[10] = (uint8_t)(plays >> 16);
        g_blk[11] = (uint8_t)(plays >> 24);
    }
    flush_block();
}
