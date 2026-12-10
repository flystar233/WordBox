#pragma once
#include <stdint.h>

namespace study_history {
enum class Action : uint8_t { None, Remembered, Forgot, Known, Undo };

struct StudyRecord {
    uint32_t generation;
    uint32_t check;
    uint16_t offset;
};

// Positive if committed, zero if absent, negative when Flash could not be read.
using ConfirmFn = int (*)(const StudyRecord &);

void open(uint32_t dictionary_crc);
bool settle(ConfirmFn confirm);
bool stage(unsigned word, uint8_t book, Action action, uint32_t device_seconds, const StudyRecord &record);
void commit();
bool calibrate(uint32_t unix_seconds);
bool clock_known();
}
