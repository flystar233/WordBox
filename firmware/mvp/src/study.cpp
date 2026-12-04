#include "study.h"
#include <esp_partition.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

namespace study {
namespace {
constexpr uint32_t bank_size = 0x10000, magic = 0x32534357;  // WCS2
constexpr uint32_t no_word = 0xFFFFFFFFu;
struct Record { uint32_t word, value; Round round; uint16_t pad; uint32_t check; };
struct Header { uint32_t id, crc, words, generation; Round round; uint16_t pad; uint32_t check; };
static_assert(sizeof(Record) == 40, "Record must have no implicit padding");
static_assert(sizeof(Header) == 48, "Header must have no implicit padding");
const esp_partition_t *part;
uint8_t *states;
uint32_t count, crc, generation, tail;
int active = -1;
Round current{};
struct Undo {
    bool valid;
    uint32_t word;
    uint8_t prev_state;
    Round prev_round;
};
Undo last_undo{};

uint32_t hash(const void *p, size_t n, uint32_t h = 2166136261u) {
    auto b = static_cast<const uint8_t *>(p);
    while (n--) h = (h ^ *b++) * 16777619u;
    return h;
}
uint32_t start_log() { return (sizeof(Header) + count + 3) & ~3u; }
bool read(uint32_t at, void *p, size_t n) { return esp_partition_read(part, at, p, n) == ESP_OK; }
bool write(uint32_t at, const void *p, size_t n) { return esp_partition_write(part, at, p, n) == ESP_OK; }
bool valid(const Round &r) {
    return r.left <= capacity && r.passed <= capacity &&
        r.left + r.passed <= capacity && (r.retried >> r.left) == 0 && r.pad == 0;
}

bool load(int bank, Header &h) {
    const uint32_t base = bank * bank_size;
    return read(base, &h, sizeof h) && h.id == magic && h.crc == crc && h.words == count &&
        h.pad == 0 && valid(h.round) &&
        read(base + sizeof h, states, count) &&
        h.check == hash(states, count, hash(&h, offsetof(Header, check)));
}

bool compact() {
    const int bank = active == 0 ? 1 : 0;
    const uint32_t base = bank * bank_size;
    Header h{};
    h.id = magic; h.crc = crc; h.words = count; h.generation = generation + 1; h.round = current;
    h.round.pad = 0; h.pad = 0;
    h.check = hash(states, count, hash(&h, offsetof(Header, check)));
    if (esp_partition_erase_range(part, base, bank_size) != ESP_OK ||
        !write(base + sizeof h, states, count) ||
        !write(base + sizeof h.id, reinterpret_cast<const uint8_t *>(&h) + sizeof h.id, sizeof h - sizeof h.id) ||
        !write(base, &h.id, sizeof h.id)) return false;
    Header saved{};
    if (!read(base, &saved, sizeof saved) || memcmp(&saved, &h, sizeof h)) return false;
    uint8_t chunk[256];
    uint32_t checked = hash(&saved, offsetof(Header, check));
    for (uint32_t i = 0; i < count;) {
        const uint32_t n = count - i < sizeof chunk ? count - i : sizeof chunk;
        if (!read(base + sizeof h + i, chunk, n)) return false;
        checked = hash(chunk, n, checked);
        i += n;
    }
    if (checked != saved.check) return false;
    // 旧银行保持不动，下次轮换时才回收。
    active = bank;
    generation = h.generation;
    tail = start_log();
    return true;
}

bool append(uint32_t word, uint32_t value, const Round &next) {
    Round clean = next;
    clean.pad = 0;
    if (!states || !valid(clean)) return false;
    if ((active < 0 || tail + sizeof(Record) > bank_size) && !compact()) return false;
    Record r{};
    r.word = word; r.value = value; r.round = clean; r.pad = 0;
    r.check = hash(&r, offsetof(Record, check));
    const uint32_t at = active * bank_size + tail;
    if (!write(at, &r, offsetof(Record, check)) || !write(at + offsetof(Record, check), &r.check, sizeof r.check)) {
        tail = bank_size;
        return false;
    }
    tail += sizeof r;
    if (word != no_word) states[word] = static_cast<uint8_t>(value);
    current = clean;
    return true;
}
}

bool open(uint32_t dictionary_crc, unsigned words) {
    free(states);
    states = nullptr;
    active = -1;
    generation = 0;
    tail = 0;
    current = {};
    last_undo = {};
    part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x45), "study");
    if (!part || part->size < 2 * bank_size || !words || words > bank_size - sizeof(Header) - sizeof(Record) - 4) return false;
    states = static_cast<uint8_t *>(calloc(words, 1));
    if (!states) return false;
    count = words; crc = dictionary_crc;
    Header a{}, b{};
    const bool av = load(0, a), bv = load(1, b);
    if (!av && !bv) { memset(states, 0, count); return true; }
    active = bv && (!av || b.generation > a.generation) ? 1 : 0;
    Header h{};
    if (!load(active, h)) { free(states); states = nullptr; return false; }
    current = h.round;
    generation = h.generation;
    const uint32_t base = active * bank_size;
    for (tail = start_log(); tail + sizeof(Record) <= bank_size; tail += sizeof(Record)) {
        Record r;
        if (!read(base + tail, &r, sizeof r)) { tail = bank_size; break; }
        const auto *bytes = reinterpret_cast<const uint8_t *>(&r);
        size_t i = 0;
        while (i < sizeof r && bytes[i] == 0xFF) ++i;
        if (i == sizeof r) break;
        if (r.pad != 0 || r.check != hash(&r, offsetof(Record, check)) || !valid(r.round) ||
            (r.word != no_word && (r.word >= count || r.value > 3))) { tail = bank_size; break; }
        if (r.word != no_word) states[r.word] = static_cast<uint8_t>(r.value);
        current = r.round;
    }
    return true;
}

bool has_progress() {
    if (current.left || current.passed) return true;
    for (uint32_t i = 0; states && i < count; ++i) if (states[i]) return true;
    return false;
}

const Round &round() { return current; }
uint8_t state(unsigned word) { return states && word < count ? states[word] : 0; }
bool begin(const Round &next) { return append(no_word, 0, next); }
bool can_undo() { return last_undo.valid; }
void clear_undo() { last_undo.valid = false; }
bool undo() {
    if (!last_undo.valid || !states || last_undo.word >= count) return false;
    if (!append(last_undo.word, last_undo.prev_state, last_undo.prev_round)) return false;
    last_undo.valid = false;
    return true;
}
bool grade(unsigned word, bool remembered) {
    if (!current.left || !states || word >= count) return false;
    const Undo snapshot = {true, word, states[word], current};
    Round next = current;
    const uint16_t card = next.cards[0];
    const bool was_retried = (next.retried & 1u) != 0;
    for (unsigned i = 1; i < next.left; ++i) next.cards[i - 1] = next.cards[i];
    next.retried >>= 1;
    uint32_t next_state;
    if (remembered) {
        --next.left;
        ++next.passed;
        // 本轮内刚点过“忘了”的词，重练答对后记为 3，下一轮再考一次；首次即答对则毕业为 1。
        next_state = was_retried ? 3u : 1u;
    } else {
        next.cards[next.left - 1] = card;
        next.retried |= static_cast<uint16_t>(1u << (next.left - 1));
        next_state = 2u;
    }
    if (!append(word, next_state, next)) return false;
    last_undo = snapshot;
    return true;
}
}
