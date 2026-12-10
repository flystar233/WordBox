#include "study.h"
#include "study_history.h"
#include <esp_attr.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <sys/time.h>

namespace study {
namespace {
// WCS3：每词 16 位，高 4 位等级，低 12 位为“到期小时 - epoch”。epoch 在每次换银行时前移，
// 12 位可表示 170 天，最长间隔 90 天 ×1.5（宽松）再加抖动不超过 149 天，仍在范围内。
constexpr uint32_t magic = 0x33534357;     // WCS3
constexpr uint32_t magic_v2 = 0x32534357;  // WCS2（旧格式，只读迁移）
constexpr uint32_t bank_v2 = 0x10000;
constexpr uint32_t no_word = 0xFFFFFFFFu;
constexpr uint32_t slot_max = 0x0FFF;
constexpr uint32_t clock_magic = 0x4B4C4357; // WCLK
constexpr uint16_t interval_hours[max_level + 1] = {0, 0, 24, 72, 168, 360, 720, 1440, 2160};
constexpr unsigned new_ring_size = 64;
// 到期时间以小时存储，两个小时槽至少留出一小时再复习。
constexpr uint32_t retry_delay_hours = 2;

struct Record { uint32_t word; uint16_t value, pad0; uint32_t clock; Round round; uint16_t pad; uint32_t check; };
struct Header { uint32_t id, crc, words, generation, epoch, clock; Round round; uint16_t pad; uint32_t check; };
static_assert(sizeof(Record) == 44, "Record must have no implicit padding");
static_assert(sizeof(Header) == 56, "Header must have no implicit padding");
struct RecordV2 { uint32_t word, value; Round round; uint16_t pad; uint32_t check; };
struct HeaderV2 { uint32_t id, crc, words, generation; Round round; uint16_t pad; uint32_t check; };
static_assert(sizeof(RecordV2) == 40, "RecordV2 layout");
static_assert(sizeof(HeaderV2) == 48, "HeaderV2 layout");

const esp_partition_t *part;
uint16_t *states;
uint32_t bank_size, count, crc, generation, tail, epoch;
uint32_t saved_clock; // 最近一次写入 Flash 的设备时钟（秒）
int active = -1;
Round current{};
struct Undo {
    bool valid;
    uint32_t word;
    uint8_t prev_level;
    uint32_t prev_due;
    Round prev_round;
};
Undo last_undo{};

// 设备时钟 = RTC 系统时间 + 偏移。RTC 时间在深睡中继续走；冷启动后 RTC 清零，
// 偏移改为从 Flash 里最后保存的时钟接着走（断电期间的时间视为没过，复习只会偏早）。
RTC_DATA_ATTR uint32_t rtc_magic;
RTC_DATA_ATTR int64_t rtc_offset;
// 最近新词的首次评分时间（设备秒），环形缓冲；放 RTC 内存，深睡不丢，冷启动清零。
RTC_DATA_ATTR uint32_t new_ring[new_ring_size];
RTC_DATA_ATTR uint8_t new_head;
unsigned scale_pct = 100;

uint32_t clock_seconds() {
    timeval tv;
    gettimeofday(&tv, nullptr);
    int64_t t = rtc_offset + tv.tv_sec;
    if (rtc_magic != clock_magic || t < saved_clock) {
        rtc_offset = static_cast<int64_t>(saved_clock) - tv.tv_sec;
        rtc_magic = clock_magic;
        t = saved_clock;
    }
    return t > UINT32_MAX ? UINT32_MAX : static_cast<uint32_t>(t);
}

uint32_t hash(const void *p, size_t n, uint32_t h = 2166136261u) {
    auto b = static_cast<const uint8_t *>(p);
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}
uint32_t start_log() { return (sizeof(Header) + count * 2 + 3) & ~3u; }
bool read(uint32_t at, void *p, size_t n) { return esp_partition_read(part, at, p, n) == ESP_OK; }
bool write(uint32_t at, const void *p, size_t n) { return esp_partition_write(part, at, p, n) == ESP_OK; }
bool valid(const Round &r) {
    return r.left <= capacity && r.passed <= capacity &&
        r.left + r.passed <= capacity && (r.retried >> r.left) == 0 && r.pad == 0;
}
bool erased(const void *p, size_t n) {
    auto b = static_cast<const uint8_t *>(p);
    while (n--) if (*b++ != 0xFF) return false;
    return true;
}

uint8_t level_of(uint16_t v) { return v >> 12; }
uint32_t due_of(uint16_t v) { return epoch + (v & slot_max); }
uint16_t encode_at(uint8_t lv, uint32_t due_h, uint32_t base_epoch) {
    if (!lv) return 0;
    uint32_t slot = due_h > base_epoch ? due_h - base_epoch : 0;
    if (slot > slot_max) slot = slot_max;
    return static_cast<uint16_t>(lv << 12 | slot);
}

uint16_t encode(uint8_t lv, uint32_t due_h) {
    return encode_at(lv, due_h, epoch);
}

bool load(int bank, Header &h) {
    const uint32_t base = bank * bank_size;
    return read(base, &h, sizeof h) && h.id == magic && h.crc == crc && h.words == count &&
        h.pad == 0 && valid(h.round) &&
        read(base + sizeof h, states, count * 2) &&
        h.check == hash(states, count * 2, hash(&h, offsetof(Header, check)));
}

int history_record_committed(const study_history::StudyRecord &ref) {
    if (ref.offset < start_log() || ref.offset + sizeof(Record) > bank_size) return 0;
    bool failed = false;
    for (uint32_t base = 0; base < 2 * bank_size; base += bank_size) {
        Header header;
        if (!read(base, &header, sizeof header)) { failed = true; continue; }
        if (header.id != magic || header.generation != ref.generation || header.crc != crc) continue;
        Record record;
        if (!read(base + ref.offset, &record, sizeof record)) return -1;
        return record.check == ref.check && record.check == hash(&record, offsetof(Record, check));
    }
    return failed ? -1 : 0;
}

bool compact() {
    const int bank = active == 0 ? 1 : 0;
    const uint32_t base = bank * bank_size;
    const uint32_t clock = clock_seconds();
    Header h{};
    h.id = magic; h.crc = crc; h.words = count; h.generation = generation + 1;
    h.epoch = clock / 3600 > epoch ? clock / 3600 : epoch;
    h.clock = clock; h.round = current;
    h.round.pad = 0; h.pad = 0;
    if (esp_partition_erase_range(part, base, bank_size) != ESP_OK) return false;
    h.check = hash(&h, offsetof(Header, check));
    constexpr uint32_t chunk_words = 512;
    uint16_t chunk[chunk_words];
    for (uint32_t i = 0; i < count;) {
        const uint32_t n = count - i < chunk_words ? count - i : chunk_words;
        for (uint32_t j = 0; j < n; ++j) {
            const uint16_t v = states[i + j];
            chunk[j] = encode_at(level_of(v), due_of(v), h.epoch);
        }
        if (!write(base + sizeof h + i * 2, chunk, n * 2)) return false;
        h.check = hash(chunk, n * 2, h.check);
        i += n;
    }
    if (!write(base + sizeof h.id, reinterpret_cast<const uint8_t *>(&h) + sizeof h.id, sizeof h - sizeof h.id))
        return false;
    Header saved{};
    if (!read(base, &saved, sizeof saved) || saved.id != UINT32_MAX) return false;
    saved.id = h.id;
    if (memcmp(&saved, &h, sizeof h)) return false;
    uint32_t checked = hash(&saved, offsetof(Header, check));
    for (uint32_t i = 0; i < count;) {
        const uint32_t n = count - i < chunk_words ? count - i : chunk_words;
        if (!read(base + sizeof h + i * 2, chunk, n * 2)) return false;
        checked = hash(chunk, n * 2, checked);
        i += n;
    }
    if (checked != saved.check) return false;
    // 校验通过后写提交标记，再切换 RAM 的到期基准和活动银行。
    if (!write(base, &h.id, sizeof h.id)) return false;
    for (uint32_t i = 0; i < count; ++i)
        states[i] = encode_at(level_of(states[i]), due_of(states[i]), h.epoch);
    epoch = h.epoch;
    active = bank;
    generation = h.generation;
    tail = start_log();
    saved_clock = clock;
    return true;
}

// lv/due_h 用绝对时间传入，换银行（epoch 前移）后再编码，避免编码与 epoch 错位。
bool append(uint32_t word, uint8_t lv, uint32_t due_h, const Round &next,
            study_history::Action action = study_history::Action::None) {
    Round clean = next;
    clean.pad = 0;
    if (!states || !valid(clean) || !study_history::settle(history_record_committed)) return false;
    const bool out_of_range = word != no_word && lv && due_h > epoch + slot_max;
    if ((active < 0 || tail + sizeof(Record) > bank_size || out_of_range) && !compact()) {
        tail = bank_size;
        return false;
    }
    Record r{};
    r.word = word; r.value = word == no_word ? 0 : encode(lv, due_h);
    r.clock = clock_seconds(); r.round = clean;
    r.check = hash(&r, offsetof(Record, check));
    const uint32_t at = active * bank_size + tail;
    const bool track = action != study_history::Action::None;
    if (track && !study_history::stage(word, current.book, action, r.clock,
        {generation, r.check, static_cast<uint16_t>(tail)})) return false;
    if (!write(at, &r, offsetof(Record, check)) || !write(at + offsetof(Record, check), &r.check, sizeof r.check)) {
        tail = bank_size;
        return false;
    }
    tail += sizeof r;
    saved_clock = r.clock;
    if (word != no_word) states[word] = r.value;
    current = clean;
    if (track) study_history::commit();
    return true;
}

// 读旧版 WCS2（每词 1 字节：0 未见 1 已掌握 2 待重练 3 下轮巩固），转换后写成 WCS3。
bool migrate_v2() {
    if (part->size < 2 * bank_v2) return false;
    auto *old = static_cast<uint8_t *>(malloc(count));
    if (!old) return false;
    int best = -1;
    HeaderV2 bh{};
    for (int bank = 0; bank < 2; ++bank) {
        HeaderV2 h{};
        const uint32_t base = bank * bank_v2;
        if (read(base, &h, sizeof h) && h.id == magic_v2 && h.crc == crc && h.words == count &&
            h.pad == 0 && valid(h.round) && (best < 0 || h.generation > bh.generation) &&
            read(base + sizeof h, old, count) &&
            h.check == hash(old, count, hash(&h, offsetof(HeaderV2, check)))) {
            best = bank;
            bh = h;
        }
    }
    if (best < 0 || !read(best * bank_v2 + sizeof bh, old, count)) { free(old); return false; }
    Round round = bh.round;
    const uint32_t base = best * bank_v2;
    for (uint32_t at = (sizeof(HeaderV2) + count + 3) & ~3u; at + sizeof(RecordV2) <= bank_v2; at += sizeof(RecordV2)) {
        RecordV2 r;
        if (!read(base + at, &r, sizeof r) || erased(&r, sizeof r)) break;
        if (r.pad != 0 || r.check != hash(&r, offsetof(RecordV2, check)) || !valid(r.round) ||
            (r.word != no_word && (r.word >= count || r.value > 3))) break;
        if (r.word != no_word) old[r.word] = static_cast<uint8_t>(r.value);
        round = r.round;
    }
    // 旧“已掌握”只答对过一次，放到 3 天档，到期时间打散在 1～10 天内，避免同一天集中到期。
    const uint32_t t = clock_seconds() / 3600;
    epoch = t;
    for (uint32_t i = 0; i < count; ++i) {
        if (old[i] == 1) states[i] = encode(3, t + 24 + esp_random() % (9 * 24));
        else if (old[i] == 2 || old[i] == 3) states[i] = encode(1, t);
        else states[i] = 0;
    }
    free(old);
    current = round;
    generation = bh.generation;
    // 新数据写到另一个银行；旧银行保留到下一次轮换，写失败时下次开机还能重新迁移。
    active = bank_size == bank_v2 ? best : 1;
    tail = bank_size;
    compact();
    return true;
}
}

bool open(uint32_t dictionary_crc, unsigned words) {
    free(states);
    states = nullptr;
    active = -1;
    generation = epoch = tail = saved_clock = 0;
    current = {};
    last_undo = {};
    if (rtc_magic != clock_magic) { memset(new_ring, 0, sizeof new_ring); new_head = 0; }
    part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x45), "study");
    if (!part) return false;
    bank_size = (part->size / 2) & ~0xFFFu;
    // 至少留出 64 条日志的空间，否则换银行太频繁。
    if (!words || sizeof(Header) + words * 2 + 64 * sizeof(Record) > bank_size) return false;
    states = static_cast<uint16_t *>(calloc(words, 2));
    if (!states) return false;
    count = words; crc = dictionary_crc;
    study_history::open(crc);
    Header a{}, b{};
    const bool av = load(0, a), bv = load(1, b);
    if (!av && !bv) {
        if (!migrate_v2()) { memset(states, 0, count * 2); epoch = 0; }
        return true;
    }
    active = bv && (!av || b.generation > a.generation) ? 1 : 0;
    Header h{};
    if (!load(active, h)) { free(states); states = nullptr; return false; }
    current = h.round;
    generation = h.generation;
    epoch = h.epoch;
    saved_clock = h.clock;
    const uint32_t base = active * bank_size;
    for (tail = start_log(); tail + sizeof(Record) <= bank_size; tail += sizeof(Record)) {
        Record r;
        if (!read(base + tail, &r, sizeof r)) { tail = bank_size; break; }
        if (erased(&r, sizeof r)) break;
        if (r.pad != 0 || r.pad0 != 0 || r.check != hash(&r, offsetof(Record, check)) || !valid(r.round) ||
            (r.word != no_word && (r.word >= count || level_of(r.value) > max_level))) { tail = bank_size; break; }
        if (r.word != no_word) states[r.word] = r.value;
        if (r.clock > saved_clock) saved_clock = r.clock;
        current = r.round;
    }
    clock_seconds();
    study_history::settle(history_record_committed);
    return true;
}

bool has_progress() {
    if (current.left || current.passed) return true;
    for (uint32_t i = 0; states && i < count; ++i) if (states[i]) return true;
    return false;
}

const Round &round() { return current; }
uint32_t now() { return clock_seconds() / 3600; }
uint8_t level(unsigned word) { return states && word < count ? level_of(states[word]) : 0; }
uint32_t due(unsigned word) { return states && word < count ? due_of(states[word]) : 0; }
uint32_t interval(uint8_t lv) {
    return lv > max_level ? 0 : interval_hours[lv] * scale_pct / 100;
}
void set_interval_scale(unsigned percent) { scale_pct = percent < 50 ? 50 : percent > 150 ? 150 : percent; }
unsigned new_last_day() {
    const uint32_t t = clock_seconds();
    unsigned n = 0;
    for (unsigned i = 0; i < new_ring_size; ++i)
        if (new_ring[i] && t + 1 - new_ring[i] < 24u * 3600u) ++n;
    return n;
}
bool begin(const Round &next) { return append(no_word, 0, 0, next); }
bool can_undo() { return last_undo.valid; }
void clear_undo() { last_undo.valid = false; }
bool undo() {
    if (!last_undo.valid || !states || last_undo.word >= count) return false;
    if (!append(last_undo.word, last_undo.prev_level, last_undo.prev_due, last_undo.prev_round,
                study_history::Action::Undo)) return false;
    if (last_undo.prev_level == 0) { // 撤回一个新词，同时撤回它的计数
        new_head = (new_head + new_ring_size - 1) % new_ring_size;
        new_ring[new_head] = 0;
    }
    last_undo.valid = false;
    return true;
}

bool grade(unsigned word, Grade g) {
    if (!current.left || !states || word >= count) return false;
    const uint8_t lv = level(word);
    const uint32_t t = now();
    const Undo snapshot = {true, word, lv, due(word), current};
    Round next = current;
    const uint16_t card = next.cards[0];
    const bool was_retried = (next.retried & 1u) != 0;
    for (unsigned i = 1; i < next.left; ++i) next.cards[i - 1] = next.cards[i];
    next.retried >>= 1;
    uint8_t nl;
    uint32_t due_h = 0;
    if (g == Grade::Forgot) {
        nl = 1;
        if (was_retried) {
            --next.left;
            due_h = t + retry_delay_hours;
        } else {
            next.cards[next.left - 1] = card;
            next.retried |= static_cast<uint16_t>(1u << (next.left - 1));
        }
    } else {
        --next.left;
        ++next.passed;
        if (was_retried) nl = 1;              // 本轮忘过：留在学习档，下一轮再考
        else if (lv && !ahead_ok(word, t)) {  // 间隔没过一半：不升级，到期时间不变
            nl = lv;
            due_h = due(word);
        }
        else if (lv == 0) nl = g == Grade::Known ? mastered_level : 2;
        else nl = lv + 1;
        if (nl > max_level) nl = max_level;
    }
    if (!due_h) {
        uint32_t iv = interval(nl);
        // 3 天以上的间隔加 ±10% 抖动，把同一批词的到期时间错开。
        if (iv >= 72) iv = iv - iv / 10 + esp_random() % (iv / 5 + 1);
        due_h = t + iv;
    }
    const auto action = g == Grade::Forgot ? study_history::Action::Forgot
        : g == Grade::Known ? study_history::Action::Known : study_history::Action::Remembered;
    if (!append(word, nl, due_h, next, action)) return false;
    if (lv == 0) {
        new_ring[new_head] = clock_seconds() + 1; // 存“时钟 + 1”，0 表示空位
        new_head = (new_head + 1) % new_ring_size;
    }
    last_undo = snapshot;
    return true;
}
}
