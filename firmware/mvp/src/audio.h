// 读音：Opus 解码 → 16 kHz PCM → 硬件定时器更新 SDM。空闲时关闭功放。
#pragma once
#include <stdbool.h>

bool audio_init();
void audio_deinit();                 // 释放 PCM 与 Opus 解码器缓冲，为 Wi-Fi/HTTPS 腾出内存
bool audio_start(int word_index);    // 非阻塞启动播放（按键可随时打断）
void audio_tick();                   // 主循环推进功放预热、播完收尾
bool audio_busy();
bool audio_play(int word_index);     // 同步播完返回 true（测试用）
void audio_set(int prescaler, int shift);
void audio_beep(int n);
int audio_dbg(int i);
int audio_scan(int *words_bad, int *frames_bad);
void audio_mute();                   // 立刻停并关功放
