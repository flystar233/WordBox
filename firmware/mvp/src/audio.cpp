#include "audio.h"
#include "db.h"
#include "board.h"
#include "diag.h"
#include <Arduino.h>
#include <opus.h>
#include <driver/sigmadelta.h>
#include <driver/timer.h>
#include <esp_attr.h>
#include <esp_intr_alloc.h>
#include <esp_rom_gpio.h>
#include <soc/gpio_sd_struct.h>

namespace {
constexpr auto CHANNEL = SIGMADELTA_CHANNEL_0;
constexpr auto TIMER_GROUP = TIMER_GROUP_0;
constexpr auto TIMER_INDEX = TIMER_0;
constexpr int RATE = 16000;
constexpr int OSR = 8;
constexpr int OUTPUT_RATE = OSR * RATE;      // 128 kHz：把整形噪声推到 48-64 kHz，便于 22 nF RC 滤除
constexpr int TIMER_CLOCK = 80000000;  // ESP32-C3 APB，MVP 固件没有动态调频
constexpr int TIMER_DIVIDER = 5;             // 80 MHz / 5 / 128 kHz = 125（精确整除）
constexpr int FRAME_SAMPLES = 960;           // 单包最大 60 ms @ 16 kHz（兼容 20/40/60 ms）
constexpr int MAX_SAMPLES = RATE * 5 / 2;    // 最长 2.5 s 单词缓冲
constexpr int PCM_BLOCK_SAMPLES = 2048;      // 每块最多 4 KiB，避免 Wi-Fi 退出后申请大块连续内存
constexpr int PCM_BLOCK_COUNT = (MAX_SAMPLES + PCM_BLOCK_SAMPLES - 1) / PCM_BLOCK_SAMPLES;
static_assert(TIMER_CLOCK % (TIMER_DIVIDER * OUTPUT_RATE) == 0, "inexact audio timer rate");

OpusDecoder *s_dec = nullptr;
int s_dbg[4] = {0, 0, 0, 0};   // 调试：包数、首包长度、opus 返回、skip
int16_t *s_pcm[PCM_BLOCK_COUNT] = {};
bool s_ready = false;
int s_shift = 9;               // 默认 -6dB；实际值由 main 从 NVS 读出来再 audio_set
volatile int s_end = 0, s_pos = 0;
volatile bool s_playing = false;
int s_sub = 0;                 // 8x 线性插值子相位 0..7
int s_error = 0;               // 一阶误差反馈噪声整形残差（无超声峰、静音零抖动）
enum class PlayState : uint8_t { Idle, Warmup, Playing, Tail };
PlayState s_state = PlayState::Idle;
uint32_t s_state_ms = 0, s_timeout_ms = 0;
bool s_last_ok = false;

inline __attribute__((always_inline)) void write_duty(int duty) {
    // RMW 保留同一寄存器中的分频值。
    auto &reg = static_cast<volatile gpio_sd_dev_t &>(SIGMADELTA).channel[CHANNEL].val;
    reg = (reg & ~0xffu) | static_cast<uint8_t>(duty);
}

inline __attribute__((always_inline)) int16_t &pcm_sample(int pos) {
    return s_pcm[pos / PCM_BLOCK_SAMPLES][pos % PCM_BLOCK_SAMPLES];
}

void release_buffers() {
    if (s_dec) opus_decoder_destroy(s_dec);
    s_dec = nullptr;
    for (auto &block : s_pcm) {
        free(block);
        block = nullptr;
    }
}

bool IRAM_ATTR output_sample(void *) {
    if (!s_playing) return false;
    const int pos = s_pos;
    if (pos >= s_end) {
        write_duty(0);
        s_error = 0;
        s_playing = false;
        return false;
    }

    // 8x 线性插值（128 kHz）+ 一阶误差反馈：
    // 降低 16-32 kHz 超声噪声峰，避免在 NS4150B D 类功放中混频折回听觉底噪。
    const int sub = s_sub;
    const int s0 = pcm_sample(pos);
    const int s1 = (pos + 1 < s_end) ? pcm_sample(pos + 1) : 0;
    const int sample = (s0 * (OSR - sub) + s1 * sub + (OSR >> 1)) >> 3;

    const int shift = s_shift;
    const int step = 1 << shift;
    const int shaped = sample + s_error;
    const int rounded = (shaped + (step >> 1)) >> shift;
    const int duty = rounded > 127 ? 127 : rounded < -128 ? -128 : rounded;
    s_error = (duty == rounded) ? (shaped - duty * step) : 0;
    write_duty(duty);

    if (sub + 1 >= OSR) {
        s_sub = 0;
        s_pos = pos + 1;
    } else {
        s_sub = sub + 1;
    }
    return false;
}

// 仅裁掉 Opus 尾帧可能多出来的纯静音填充，不二次裁剪或淡出人声首尾（防吞清辅音首尾音）。
int trim_opus_tail(int start, int end) {
    constexpr int silence_thr = 48;  // 约 -57 dBFS，仅识别纯零填充
    constexpr int keep_tail = 320;   // 保留 20 ms 尾音护边
    int last = end;
    while (last > start) {
        const int sample = pcm_sample(last - 1);
        if (sample <= -silence_thr || sample >= silence_thr) break;
        --last;
    }
    if (last == start) return end;
    const int trimmed = last + keep_tail;
    return trimmed < end ? trimmed : end;
}

// 一个词对应一条独立的 Opus 流。返回可播放的 PCM 末尾位置，0 表示无法解码。
int decode_word(int idx, int frames, bool *frame_error = nullptr) {
    s_dbg[0] = frames;
    s_dbg[3] = pack_skip();
    if (frames <= 0 || opus_decoder_ctl(s_dec, OPUS_RESET_STATE) != OPUS_OK) return 0;
    int16_t frame_pcm[FRAME_SAMPLES];
    int samples = 0;
    for (int k = 0; k < frames && samples + FRAME_SAMPLES <= MAX_SAMPLES; k++) {
        const uint8_t *packet = nullptr;
        int len = 0;
        const bool got = pack_frame(idx, k, &packet, &len);
        if (k == 0) s_dbg[1] = got ? len : -1;
        const int n = got ? opus_decode(s_dec, packet, len, frame_pcm, FRAME_SAMPLES, 0) : 0;
        if (k == 0) s_dbg[2] = n;
        if (n <= 0) {
            if (frame_error) *frame_error = true;
            return 0;
        }
        for (int i = 0; i < n; ++i) {
            pcm_sample(samples++) = frame_pcm[i];
        }
    }
    return samples > pack_skip() ? samples : 0;
}
} // namespace

int audio_dbg(int i) { return (i >= 0 && i < 4) ? s_dbg[i] : 0; }

void audio_set(int prescaler, int shift) {
    if (!s_ready || prescaler < 1 || prescaler > 255 || shift < 8 || shift > 15) return;
    if (s_state != PlayState::Idle) audio_mute();
    sigmadelta_set_prescale(CHANNEL, prescaler);
    s_shift = shift;
}

bool audio_init() {
    const auto fail = [](int stage) {
        release_buffers();
        diag_stage(stage);
        return false;
    };
    if (s_ready) return true;
    s_dec = opus_decoder_create(RATE, 1, nullptr);
    if (!s_dec) return fail(41);
    for (int i = 0; i < PCM_BLOCK_COUNT; ++i) {
        const int remaining = MAX_SAMPLES - i * PCM_BLOCK_SAMPLES;
        const int count = remaining < PCM_BLOCK_SAMPLES ? remaining : PCM_BLOCK_SAMPLES;
        s_pcm[i] = static_cast<int16_t *>(malloc(count * sizeof(int16_t)));
        if (!s_pcm[i]) return fail(42);
    }

    sigmadelta_config_t cfg = {};
    cfg.channel = CHANNEL;
    cfg.sigmadelta_duty = 0;
    cfg.sigmadelta_prescale = 5;      // 80MHz/5 = 16MHz 载波（实测比 8MHz 干净）
    cfg.sigmadelta_gpio = PIN_AUD;
    if (sigmadelta_config(&cfg) != ESP_OK) return fail(43);

    timer_config_t timer = {};
    timer.alarm_en = TIMER_ALARM_EN;
    timer.counter_en = TIMER_PAUSE;
    timer.counter_dir = TIMER_COUNT_UP;
    timer.intr_type = TIMER_INTR_LEVEL;
    timer.auto_reload = TIMER_AUTORELOAD_EN;
    timer.divider = TIMER_DIVIDER;
    timer.clk_src = TIMER_SRC_CLK_APB;
    if (timer_init(TIMER_GROUP, TIMER_INDEX, &timer) != ESP_OK) return fail(44);
    if (timer_set_counter_value(TIMER_GROUP, TIMER_INDEX, 0) != ESP_OK ||
        timer_set_alarm_value(TIMER_GROUP, TIMER_INDEX, TIMER_CLOCK / TIMER_DIVIDER / OUTPUT_RATE) != ESP_OK ||
        timer_isr_callback_add(TIMER_GROUP, TIMER_INDEX, output_sample, nullptr, 0) != ESP_OK) {
        timer_deinit(TIMER_GROUP, TIMER_INDEX);
        return fail(44);
    }
    s_ready = true;
    diag_stage(45);
    return true;
}

void audio_deinit() {
    audio_mute();
    if (s_ready) {
        timer_isr_callback_remove(TIMER_GROUP, TIMER_INDEX);
        timer_deinit(TIMER_GROUP, TIMER_INDEX);
        s_ready = false;
    }
    release_buffers();
}

int audio_scan(int *words_bad, int *frames_bad) {
    int bad = 0, bad_frames = 0, words = 0;
    for (int i = 0; s_ready && i < db_count(); i++) {
        const int frames = pack_frames(i);
        if (frames == 0) continue;
        words++;
        bool frame_error = false;
        if (!decode_word(i, frames, &frame_error)) bad++;
        if (frame_error) bad_frames++;
    }
    if (words_bad) *words_bad = bad;
    if (frames_bad) *frames_bad = bad_frames;
    return words;
}

// n 声短促的提示音，用来给测试片段编号。
void audio_beep(int n) {
    if (n <= 0 || !s_ready || s_playing) return;
    digitalWrite(PIN_AMP_EN, HIGH);
    delay(8);
    for (int k = 0; k < n; k++) {
        for (int i = 0; i < 60; i++) {
            sigmadelta_set_duty(CHANNEL, 60);
            esp_rom_delay_us(500);
            sigmadelta_set_duty(CHANNEL, -60);
            esp_rom_delay_us(500);
        }
        sigmadelta_set_duty(CHANNEL, 0);
        delay(120);
    }
    digitalWrite(PIN_AMP_EN, LOW);
}

void audio_mute() {
    s_playing = false;
    s_state = PlayState::Idle;
    if (s_ready) {
        timer_pause(TIMER_GROUP, TIMER_INDEX);
        sigmadelta_set_duty(CHANNEL, 0);
    }
    digitalWrite(PIN_AMP_EN, LOW);
}

bool audio_busy() { return s_state != PlayState::Idle; }

bool audio_start(int idx) {
    audio_mute();
    s_last_ok = false;
    diag_play_begin(idx);
    const int end = s_ready ? decode_word(idx, pack_frames(idx)) : 0;
    if (!end) { diag_stage(DIAG_NO_AUDIO); return false; }
    diag_stage(DIAG_DECODE_DONE);

    const int play_start = pack_skip();
    const int play_end = trim_opus_tail(play_start, end);
    if (play_end <= play_start) { diag_stage(DIAG_NO_AUDIO); return false; }

    s_pos = play_start;
    s_end = play_end;
    s_sub = 0;
    s_error = 0;
    sigmadelta_set_duty(CHANNEL, 0);
    if (timer_set_counter_value(TIMER_GROUP, TIMER_INDEX, 0) != ESP_OK) {
        diag_stage(DIAG_OUTPUT_ERROR);
        return false;
    }
    s_timeout_ms = static_cast<uint32_t>(
        (static_cast<uint64_t>(play_end - play_start) * 1000u) / RATE) + 400u;
    diag_stage(DIAG_AMP_ENABLE);
    digitalWrite(PIN_AMP_EN, HIGH);
    s_state = PlayState::Warmup;
    s_state_ms = millis();
    return true;
}

void audio_tick() {
    if (s_state == PlayState::Idle) return;
    const uint32_t now = millis();
    if (s_state == PlayState::Warmup) {
        // NS4150B 配合 Bypass=1uF 启动建立约 35–45 ms；等稳态解锁再出首音，防止吞短词开头。
        if (now - s_state_ms < 45u) return;
        diag_stage(DIAG_PLAYING);
        s_playing = true;
        if (timer_start(TIMER_GROUP, TIMER_INDEX) != ESP_OK) {
            audio_mute();
            diag_stage(DIAG_OUTPUT_ERROR);
            return;
        }
        s_state = PlayState::Playing;
        s_state_ms = now;
        return;
    }
    if (s_state == PlayState::Playing) {
        if (!s_playing) {
            timer_pause(TIMER_GROUP, TIMER_INDEX);
            sigmadelta_set_duty(CHANNEL, 0);
            s_state = PlayState::Tail;
            s_state_ms = now;
            return;
        }
        if (now - s_state_ms >= s_timeout_ms) {
            audio_mute();
            diag_stage(DIAG_OUTPUT_ERROR);
        }
        return;
    }
    // PlayState::Tail：让 RC 与喇叭完整吐完尾音再关功放，防止吞尾音。
    if (now - s_state_ms >= 15u) {
        audio_mute();
        s_last_ok = true;
        diag_play_done();
    }
}

bool audio_play(int idx) {
    if (!audio_start(idx)) return false;
    while (audio_busy()) {
        audio_tick();
        delay(5);
    }
    return s_last_ok;
}
