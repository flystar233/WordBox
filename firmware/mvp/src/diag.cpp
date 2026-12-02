#include "diag.h"
#include <esp_attr.h>
#include <esp_partition.h>
#include <esp_sleep.h>
#include <esp_system.h>

namespace {
constexpr uint32_t RTC_MAGIC = 0x57434432;
constexpr uint32_t LOG_MAGIC = 0x32444357;  // Flash 中的字节：WCD2
constexpr uint32_t SECTOR_SIZE = 4096;     // 只用 progress 的首扇区；后面留给帧缓存
constexpr uint32_t NO_WORD = UINT32_MAX;

struct Breadcrumb {
    uint32_t magic;
    uint32_t stage;
    uint32_t word;
    uint32_t key;
    uint32_t plays;
};
RTC_NOINIT_ATTR volatile Breadcrumb g_last;

// Flash 小端，32 字节/条：magic, 类型, 原因, 阶段, 词序号, 按键阶段, 参数 A, 参数 B。
// 类型 1 = 启动快照（A 为上次运行完成的播放次数；B 的位 0 标记 RTC 是否有效，
// 位 1～7 是唤醒原因，位 8～31 是唤醒 GPIO 掩码）。
// 类型 2 = 扫描结果（A 为扫描词数，B 为坏词数 << 16 | 坏帧数）。
struct Record {
    uint32_t magic, kind, reason, stage, word, key, a, b;
};
static_assert(sizeof(Record) == 32, "diagnostic record layout");
RTC_NOINIT_ATTR Record g_pending;  // 最早一条尚未写入 Flash 的启动快照
constexpr uint32_t LEGACY_MAGIC = 0x54534357;  // WCST

const esp_partition_t *g_part = nullptr;
uint32_t g_off = 0;
uint32_t g_reason = 0;

void retain(const Record &record) {
    g_pending.magic = 0;
    asm volatile ("" ::: "memory");
    g_pending.kind = record.kind;
    g_pending.reason = record.reason;
    g_pending.stage = record.stage;
    g_pending.word = record.word;
    g_pending.key = record.key;
    g_pending.a = record.a;
    g_pending.b = record.b;
    asm volatile ("" ::: "memory");
    g_pending.magic = LOG_MAGIC;
}

bool append(const Record &record) {
    if (!g_part || g_off >= SECTOR_SIZE) return false;
    // 先写内容，最后写标记。断电留下的半条记录不会被当成有效记录。
    const auto payload = esp_partition_write(g_part, g_off + sizeof(record.magic),
                                              &record.kind, sizeof(record) - sizeof(record.magic));
    const bool committed = payload == ESP_OK &&
        esp_partition_write(g_part, g_off, &record.magic, sizeof(record.magic)) == ESP_OK;
    g_off += sizeof(record);  // 写失败也不重用该槽，避免叠写半条记录
    return committed;
}

bool prepare_boot_slots(uint32_t count) {
    if (g_off + count * sizeof(Record) <= SECTOR_SIZE) return true;
    if (esp_partition_erase_range(g_part, 0, SECTOR_SIZE) != ESP_OK) return false;
    g_off = 0;
    return true;
}
} // namespace

void diag_boot() {
    g_reason = static_cast<uint32_t>(esp_reset_reason());
    const bool valid = g_reason != ESP_RST_POWERON && g_last.magic == RTC_MAGIC;
    const auto wake = esp_sleep_get_wakeup_cause();
    const uint32_t pins = wake == ESP_SLEEP_WAKEUP_GPIO ? static_cast<uint32_t>(esp_sleep_get_gpio_wakeup_status()) : 0;
    const uint32_t flags = (pins << 8) | ((static_cast<uint32_t>(wake) & 0x7f) << 1) | (valid ? 1u : 0u);
    const Record boot = {LOG_MAGIC, 1, g_reason, valid ? g_last.stage : 0,
                         valid ? g_last.word : NO_WORD, valid ? g_last.key : 0,
                         valid ? g_last.plays : 0, flags};
    const bool has_pending = g_reason != ESP_RST_POWERON && g_pending.magic == LOG_MAGIC;
    if (!has_pending) retain(boot);
    asm volatile ("" ::: "memory");
    g_last.magic = 0;
    g_last.stage = 0;
    g_last.word = NO_WORD;
    g_last.key = 0;
    g_last.plays = 0;
    g_last.magic = RTC_MAGIC;

#ifndef WC_DEBUG
    g_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA,
                                      static_cast<esp_partition_subtype_t>(0x42), "progress");
    if (!g_part || g_part->size < SECTOR_SIZE) { g_part = nullptr; return; }
    uint32_t magic = 0;
    if (esp_partition_read(g_part, 0, &magic, sizeof(magic)) != ESP_OK) { g_part = nullptr; return; }
    if (magic == LEGACY_MAGIC) {
        g_off = SECTOR_SIZE;  // 旧 WCST 格式，首次启动时迁移
    } else {
        // 找最后一个用过的槽，跳过部分写入或写失败留下的空洞。
        g_off = 0;
        for (uint32_t off = 0; off < SECTOR_SIZE; off += sizeof(Record)) {
            uint32_t raw[sizeof(Record) / sizeof(uint32_t)];
            if (esp_partition_read(g_part, off, raw, sizeof(raw)) != ESP_OK) { g_part = nullptr; return; }
            for (uint32_t value : raw) {
                if (value != UINT32_MAX) { g_off = off + sizeof(Record); break; }
            }
        }
    }
    uint32_t slots = has_pending ? 2 : 1;
#ifdef WC_AUDIO_SCAN
    ++slots;
#endif
#ifdef WC_SELFTEST
    ++slots;
#endif
    if (!prepare_boot_slots(slots) || !append(g_pending)) return;
    if (has_pending) retain(boot);
    if (!has_pending || append(g_pending)) g_pending.magic = 0;
#endif
}

void diag_report(uint32_t a, uint32_t b) {
    append({LOG_MAGIC, 2, g_reason, g_last.stage, g_last.word, g_last.key, a, b});
}

void diag_selftest(bool first, bool second) {
    append({LOG_MAGIC, 3, g_reason, g_last.stage, g_last.word, g_last.key, first, second});
}

void diag_stage(uint8_t stage) {
    g_last.stage = stage;
}

void diag_key(uint8_t stage) {
    g_last.key = stage;
    g_last.word = NO_WORD;
    diag_stage(stage);
}

void diag_play_begin(int idx) {
    g_last.word = static_cast<uint32_t>(idx);
    diag_stage(DIAG_DECODING);
}

void diag_play_done() {
    g_last.plays++;
    diag_stage(DIAG_PLAY_DONE);
}
