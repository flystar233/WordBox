#include "study_history.h"
#include <esp_attr.h>
#include <esp_partition.h>
#include <esp_system.h>
#include <soc/esp32c3/rtc.h>
#include <stddef.h>

namespace study_history {
namespace {
// The first sector is diagnostics, followed by four 8 KiB frame dumps.
constexpr uint32_t start = 0x9000;
constexpr uint32_t sector_size = 4096;
constexpr uint32_t magic = 0x31484357; // WCH1
constexpr uint32_t clock_magic = 0x57434C4B;
constexpr uint32_t saved = 0x54494D43;
constexpr uint32_t min_unix = 1577836800; // 2020-01-01
constexpr uint32_t max_unix = 4102444800; // 2100-01-01

struct Header { uint32_t id, sequence, stream, crc, check; };
struct Event {
    uint32_t time, unix_time, generation, study_check;
    uint16_t word, offset;
    uint8_t action, book;
    uint16_t reserved;
    uint32_t check, commit;
};
static_assert(sizeof(Header) == 20 && sizeof(Event) == 32, "Study history layout");

struct ClockAnchor { uint32_t magic; int64_t reference, offset; };
RTC_NOINIT_ATTR ClockAnchor clock_anchor;
const esp_partition_t *part;
uint32_t slots, sector, sequence, stream, crc, tail, pending_at;
Event pending;
bool active;

uint32_t hash(const void *data, size_t size) {
    auto bytes = static_cast<const uint8_t *>(data);
    uint32_t value = 2166136261u;
    while (size--) value = (value ^ *bytes++) * 16777619u;
    return value;
}

int64_t rtc_seconds() {
    return static_cast<int64_t>(esp_rtc_get_time_us() / 1000000);
}

uint32_t wall_seconds() {
    if (clock_anchor.magic != clock_magic) return 0;
    const int64_t now = rtc_seconds();
    if (now < clock_anchor.reference) {
        clock_anchor.magic = 0;
        return 0;
    }
    const int64_t unix_time = now + clock_anchor.offset;
    return unix_time >= min_unix && unix_time < max_unix ? static_cast<uint32_t>(unix_time) : 0;
}

uint32_t address(uint32_t index) { return start + index * sector_size; }

bool finish(uint32_t marker) {
    if (esp_partition_write(part, pending_at + offsetof(Event, commit), &marker, sizeof marker) != ESP_OK)
        return false;
    pending_at = 0;
    return true;
}

bool rotate() {
    const uint32_t next = sequence ? (sector + 1) % slots : 0;
    const uint32_t at = address(next);
    Header header{magic, sequence + 1, stream, crc, 0};
    header.check = hash(&header, offsetof(Header, check));
    if (esp_partition_erase_range(part, at, sector_size) != ESP_OK ||
        esp_partition_write(part, at, &header, sizeof header) != ESP_OK) return false;
    sector = next;
    sequence = header.sequence;
    tail = sizeof header;
    active = true;
    return true;
}
}

void open(uint32_t dictionary_crc) {
    if (esp_reset_reason() == ESP_RST_POWERON) clock_anchor.magic = 0;
    part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x42), "progress");
    crc = dictionary_crc;
    slots = part && part->size > start ? (part->size - start) / sector_size : 0;
    sequence = sector = pending_at = 0;
    active = false;
    if (!slots) return;
    Header newest{};
    for (uint32_t i = 0; i < slots; ++i) {
        Header candidate;
        if (esp_partition_read(part, address(i), &candidate, sizeof candidate) != ESP_OK) {
            // Preserve existing history if its newest sector cannot be identified.
            slots = 0;
            return;
        }
        if (candidate.id != magic || candidate.sequence <= sequence ||
            candidate.check != hash(&candidate, offsetof(Header, check))) continue;
        newest = candidate;
        sequence = candidate.sequence;
        sector = i;
    }
    if (!sequence || newest.crc != crc) {
        stream = esp_random();
        if (!stream) stream = 1;
        return;
    }
    stream = newest.stream;
    active = true;
    uint32_t last_pending = 0;
    for (tail = sizeof(Header); tail + sizeof(Event) <= sector_size; tail += sizeof(Event)) {
        Event event;
        if (esp_partition_read(part, address(sector) + tail, &event, sizeof event) != ESP_OK) {
            slots = 0;
            return;
        }
        const auto bytes = reinterpret_cast<const uint8_t *>(&event);
        size_t i = 0;
        while (i < sizeof event && bytes[i] == 0xff) ++i;
        if (i == sizeof event) break;
        if (event.check == hash(&event, offsetof(Event, check))) {
            last_pending = event.commit != saved && event.commit != 0 ? address(sector) + tail : 0;
            pending = event;
        }
    }
    pending_at = last_pending;
}

bool settle(ConfirmFn confirm) {
    if (!pending_at) return true;
    const int valid = confirm({pending.generation, pending.study_check, pending.offset});
    return valid >= 0 && finish(valid ? saved : 0);
}

bool stage(unsigned word, uint8_t book, Action action, uint32_t device_seconds, const StudyRecord &record) {
    if (!slots) return true;
    if (pending_at) return false;
    if ((!active || tail + sizeof(Event) > sector_size) && !rotate()) return false;
    Event event{device_seconds, wall_seconds(), record.generation, record.check, static_cast<uint16_t>(word),
                record.offset, static_cast<uint8_t>(action), book, 0, 0, UINT32_MAX};
    event.check = hash(&event, offsetof(Event, check));
    const uint32_t at = address(sector) + tail;
    tail += sizeof event;
    if (esp_partition_write(part, at, &event, offsetof(Event, commit)) != ESP_OK) return false;
    pending_at = at;
    pending = event;
    return true;
}

void commit() {
    if (pending_at) finish(saved);
}

bool calibrate(uint32_t unix_seconds) {
    if (unix_seconds < min_unix || unix_seconds >= max_unix) return false;
    const int64_t reference = rtc_seconds();
    clock_anchor = {clock_magic, reference, static_cast<int64_t>(unix_seconds) - reference};
    return true;
}

bool clock_known() { return wall_seconds() != 0; }
}
