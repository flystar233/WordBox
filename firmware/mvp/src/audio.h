// 读音：Opus 解码 → 16 kHz PCM → 硬件定时器更新 SDM。空闲时关闭功放。
#pragma once
#include <stdbool.h>

bool audio_init();
bool audio_play(int word_index);     // 完整播完返回 true
void audio_set(int prescaler, int shift);
void audio_beep(int n);
int audio_dbg(int i);
int audio_scan(int *words_bad, int *frames_bad);
void audio_mute();                   // 立刻停并关功放
