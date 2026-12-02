// 运行阶段只写 RTC；启动时把上次阶段与本次复位原因追加到 progress。
#pragma once
#include <stdint.h>

enum : uint8_t {
    DIAG_DECODING = 1,
    DIAG_DECODE_DONE = 2,
    DIAG_AMP_ENABLE = 3,
    DIAG_PLAYING = 4,
    DIAG_PLAY_DONE = 5,
    DIAG_NO_AUDIO = 6,
    DIAG_SLEEP = 7,
    DIAG_OUTPUT_ERROR = 8,
    DIAG_WAKE_CONFIG_ERROR = 47,
    DIAG_FB_ERROR = 48,
};

void diag_boot();
void diag_stage(uint8_t stage);
void diag_key(uint8_t stage);
void diag_play_begin(int idx);
void diag_play_done();
void diag_report(uint32_t a, uint32_t b); // 仅供启动时的音频扫描写报告
void diag_selftest(bool first, bool second);
