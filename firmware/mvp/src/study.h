#pragma once
#include <stdint.h>

// 学习记录：Leitner 间隔复习。每词一个等级和一个到期时间（设备时钟，单位小时）。
//   等级 0      未见
//   等级 1      学习中：本轮忘过或刚重练答对，下一轮立刻再考
//   等级 2..8   复习间隔依次为 1 / 3 / 7 / 15 / 30 / 60 / 90 天
// 到期时答对或“已熟跳过”升一级；新词答对到 1 天档，新词跳过直接到 7 天档；答错回到等级 1。
// 间隔已过一半就按到期处理；没过一半时答对不升级，到期时间也不变。
// 间隔可整体缩放（复习强度），只影响之后的排期。
namespace study {
constexpr int capacity = 10;
constexpr uint8_t max_level = 8;
constexpr uint8_t mastered_level = 4; // 间隔达到 7 天即计入“已掌握”

struct Round {
    uint16_t cards[capacity]; // 当前词书内的词号
    uint16_t retried;         // bit i 表示 cards[i] 在本轮曾点过“忘了”
    uint8_t book, left, passed, pad;
};
static_assert(sizeof(Round) == 26, "Round must have no implicit padding");

template <typename ShouldRemove>
bool remove_cards(Round &round, ShouldRemove should_remove) {
    uint8_t kept = 0;
    uint16_t retried = 0;
    for (uint8_t i = 0; i < round.left; ++i) {
        if (should_remove(round.cards[i])) continue;
        round.cards[kept] = round.cards[i];
        if (round.retried & (1u << i)) retried |= 1u << kept;
        ++kept;
    }
    const bool changed = kept != round.left;
    round.left = kept;
    round.retried = retried;
    return changed;
}

enum class Grade : uint8_t {
    Forgot,     // 揭晓后点“忘了”
    Remembered, // 揭晓后点“记得”
    Known,      // 未揭晓直接“已熟跳过”
};

bool open(uint32_t dictionary_crc, unsigned words);
bool has_progress();
const Round &round();
uint32_t now();               // 设备时钟（小时）：深睡期间继续走，冷启动从上次保存的时间接着走
uint8_t level(unsigned word); // 0..max_level
uint32_t due(unsigned word);  // 到期时间（设备小时），level 为 0 时无意义
uint32_t interval(uint8_t level);          // 该等级的复习间隔（小时，已按复习强度缩放，不含抖动）
void set_interval_scale(unsigned percent); // 复习强度：70 / 100 / 150
unsigned new_last_day();                   // 最近 24 小时内第一次评分的新词数（冷启动后清零）
inline bool ahead_ok(unsigned word, uint32_t now) { // 过了间隔一半，可以按到期处理
    return level(word) && now + interval(level(word)) / 2 >= due(word);
}
inline bool mastered(unsigned word) { return level(word) >= mastered_level; }
bool begin(const Round &next);
bool grade(unsigned word, Grade g);
bool can_undo();
bool undo();
void clear_undo();
}
