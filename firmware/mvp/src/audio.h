// 读音：libopus 解码 → 16kHz PCM → 定时器中断写 SDM（8MHz 载波，空闲关掉）
#pragma once
#include <stdbool.h>

bool audio_init();
bool audio_play(int word_index);     // 播完返回 false 表示没有读音
bool audio_busy();
void audio_set(int prescaler, int shift);
int audio_level();
void audio_beep(int n);
int audio_scan(int *words_bad, int *frames_bad);
void audio_lock();
void audio_unlock();
void audio_mute();                   // 立刻停并关功放
