// 崩溃/复位诊断：把复位原因和阶段写进 progress 分区（不依赖串口）
#pragma once
#include <stdint.h>

void diag_boot();          // setup 里先调：清空并记下本次复位原因
void diag_stage(uint8_t s);
void diag_audio(uint8_t prescale, uint8_t shift);
void diag_report(uint32_t a, uint32_t b); // 记当前阶段
