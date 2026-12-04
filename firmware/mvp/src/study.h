#pragma once
#include <stdint.h>

namespace study {
constexpr int capacity = 10;
struct Round {
    uint16_t cards[capacity]; // 当前词书内的词号
    uint16_t retried;         // bit i 表示 cards[i] 在本轮曾点过“忘了”
    uint8_t book, left, passed, pad;
};
static_assert(sizeof(Round) == 26, "Round must have no implicit padding");

bool open(uint32_t dictionary_crc, unsigned words);
bool has_progress();
const Round &round();
uint8_t state(unsigned word); // 0 未见，1 已掌握，2 待重练，3 下轮巩固
bool begin(const Round &next);
bool grade(unsigned word, bool remembered);
bool can_undo();
bool undo();
void clear_undo();
}
