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
constexpr int OSR = 4;
constexpr int OUTPUT_RATE = OSR * RATE;
constexpr int TIMER_CLOCK = 80000000;  // ESP32-C3 APB，MVP 固件没有动态调频
constexpr int TIMER_DIVIDER = 2;
constexpr int MAX_FRAMES = 32;
constexpr int FRAME_SAMPLES = 960;
constexpr int MAX_SAMPLES = FRAME_SAMPLES * MAX_FRAMES;
static_assert(TIMER_CLOCK % (TIMER_DIVIDER * OUTPUT_RATE) == 0, "inexact audio timer rate");

OpusDecoder *s_dec = nullptr;
int s_dbg[4] = {0, 0, 0, 0};   // 调试：包数、首包长度、opus 返回、skip
int16_t *s_pcm = nullptr;
bool s_ready = false;
int s_shift = 9;               // 默认 -6dB；实际值由 main 从 NVS 读出来再 audio_set
volatile int s_end = 0, s_pos = 0;
volatile bool s_playing = false;
int s_sub = 0;                 // 4x 线性插值子相位 0..3
int s_err1 = 0, s_err2 = 0;    // 二阶误差反馈噪声整形历史误差
uint32_t s_rng = 0x12345678u;  // 轻量 TPDF 抖动，打散静音区极限环空闲音

inline __attribute__((always_inline)) void write_duty(int duty) {
    // RMW 保留同一寄存器中的分频值。
    auto &reg = static_cast<volatile gpio_sd_dev_t &>(SIGMADELTA).channel[CHANNEL].val;
    reg = (reg & ~0xffu) | static_cast<uint8_t>(duty);
}

bool IRAM_ATTR output_sample(void *) {
    if (!s_playing) return false;
    const int pos = s_pos;
    if (pos >= s_end) {
        write_duty(0);
        s_err1 = s_err2 = 0;
        s_playing = false;
        return false;
    }

    // 4x 线性插值：相比零阶保持，将 16 kHz 采样镜像压低约 20 dB。
    const int sub = s_sub;
    const int s0 = s_pcm[pos];
    const int s1 = (pos + 1 < s_end) ? s_pcm[pos + 1] : 0;
    const int sample = (s0 * (OSR - sub) + s1 * sub + (OSR >> 1)) >> 2;

    // 二阶误差反馈噪声整形（NTF = (1 - z^-1)^2）+ 极微弱 TPDF 抖动：
    // 将量化噪声进一步推向高频（RC 与人耳敏感区之外），同时抑制静音区空闲音。
    const int shift = s_shift;
    const int step = 1 << shift;
    uint32_t r = s_rng;
    r ^= r << 13;
    r ^= r >> 17;
    r ^= r << 5;
    s_rng = r;
    const int dither = (static_cast<int>(r & 3u) - static_cast<int>((r >> 2) & 3u)) << (shift - 4);
    const int shaped = sample + (s_err1 << 1) - s_err2;
    const int rounded = (shaped + dither + (step >> 1)) >> shift;
    const int duty = rounded > 127 ? 127 : rounded < -128 ? -128 : rounded;
    if (duty == rounded) {
        s_err2 = s_err1;
        s_err1 = shaped - duty * step;
    } else {
        s_err1 = s_err2 = 0;
    }
    write_duty(duty);

    if (sub + 1 >= OSR) {
        s_sub = 0;
        s_pos = pos + 1;
    } else {
        s_sub = sub + 1;
    }
    return false;
}

// 裁剪首尾多余静音并做短淡入淡出，缩短“功放开着但未发声”的底噪暴露窗口。
void trim_and_fade(int16_t *pcm, int start, int end, int &out_start, int &out_end) {
    constexpr int win = 64;        // 4 ms 窗
    constexpr int avg_thr = 160;   // 约 -46 dBFS，保守保留清辅音与气音尾音
    constexpr int peak_thr = 320;  // 约 -40 dBFS
    constexpr int margin = 256;    // 前后各留 16 ms 护边
    constexpr int fade = 128;      // 首尾各 8 ms 线性淡入淡出

    int first = -1, last = -1;
    for (int i = start; i < end; i += win) {
        const int stop = (i + win < end) ? (i + win) : end;
        int32_t sum = 0;
        int peak = 0;
        for (int j = i; j < stop; ++j) {
            const int v = pcm[j] < 0 ? -pcm[j] : pcm[j];
            sum += v;
            if (v > peak) peak = v;
        }
        const int len = stop - i;
        if (sum >= avg_thr * len || peak >= peak_thr) {
            if (first < 0) first = i;
            last = stop;
        }
    }
    if (first >= 0 && last > first) {
        out_start = first - margin > start ? first - margin : start;
        out_end = last + margin < end ? last + margin : end;
    } else {
        out_start = start;
        out_end = end;
    }
    const int n = out_end - out_start;
    const int flen = n / 2 < fade ? n / 2 : fade;
    for (int i = 0; i < flen; ++i) {
        pcm[out_start + i] = static_cast<int16_t>((static_cast<int32_t>(pcm[out_start + i]) * i) / flen);
        pcm[out_end - 1 - i] = static_cast<int16_t>((static_cast<int32_t>(pcm[out_end - 1 - i]) * i) / flen);
    }
}

// 一个词对应一条独立的 Opus 流。返回可播放的 PCM 末尾位置，0 表示无法解码。
int decode_word(int idx, int frames, bool *frame_error = nullptr) {
    s_dbg[0] = frames;
    s_dbg[3] = pack_skip();
    if (frames <= 0 || opus_decoder_ctl(s_dec, OPUS_RESET_STATE) != OPUS_OK) return 0;
    if (frames > MAX_FRAMES) frames = MAX_FRAMES;  // 保留长词条的前 32 帧
    int samples = 0;
    for (int k = 0; k < frames; k++) {
        const uint8_t *packet = nullptr;
        int len = 0;
        const bool got = pack_frame(idx, k, &packet, &len);
        if (k == 0) s_dbg[1] = got ? len : -1;
        const int n = got ? opus_decode(s_dec, packet, len, s_pcm + samples, FRAME_SAMPLES, 0) : 0;
        if (k == 0) s_dbg[2] = n;
        if (n <= 0) {
            if (frame_error) *frame_error = true;
            return 0;
        }
        samples += n;
    }
    return samples > pack_skip() ? samples : 0;
}
} // namespace

int audio_dbg(int i) { return (i >= 0 && i < 4) ? s_dbg[i] : 0; }

void audio_set(int prescaler, int shift) {
    if (!s_ready || s_playing || prescaler < 1 || prescaler > 255 || shift < 8 || shift > 15) return;
    sigmadelta_set_prescale(CHANNEL, prescaler);
    s_shift = shift;
}

bool audio_init() {
    const auto fail = [](int stage) {
        if (s_dec) opus_decoder_destroy(s_dec);
        free(s_pcm);
        s_dec = nullptr;
        s_pcm = nullptr;
        diag_stage(stage);
        return false;
    };
    if (s_ready) return true;
    s_dec = opus_decoder_create(RATE, 1, nullptr);
    if (!s_dec) return fail(41);
    s_pcm = static_cast<int16_t *>(malloc(MAX_SAMPLES * sizeof(int16_t)));
    if (!s_pcm) return fail(42);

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
    if (s_ready) {
        timer_pause(TIMER_GROUP, TIMER_INDEX);
        sigmadelta_set_duty(CHANNEL, 0);
    }
    digitalWrite(PIN_AMP_EN, LOW);
}

bool audio_play(int idx) {
    diag_play_begin(idx);
    const int end = s_ready ? decode_word(idx, pack_frames(idx)) : 0;
    if (!end) { diag_stage(DIAG_NO_AUDIO); return false; }
    diag_stage(DIAG_DECODE_DONE);

    int play_start = pack_skip(), play_end = end;
    trim_and_fade(s_pcm, pack_skip(), end, play_start, play_end);
    if (play_end <= play_start) { diag_stage(DIAG_NO_AUDIO); return false; }

    s_pos = play_start;
    s_end = play_end;
    s_sub = 0;
    s_err1 = s_err2 = 0;
    sigmadelta_set_duty(CHANNEL, 0);
    if (timer_set_counter_value(TIMER_GROUP, TIMER_INDEX, 0) != ESP_OK) {
        diag_stage(DIAG_OUTPUT_ERROR);
        return false;
    }
    diag_stage(DIAG_AMP_ENABLE);
    digitalWrite(PIN_AMP_EN, HIGH);
    delay(20);
    diag_stage(DIAG_PLAYING);
    s_playing = true;
    if (timer_start(TIMER_GROUP, TIMER_INDEX) != ESP_OK) {
        audio_mute();
        diag_stage(DIAG_OUTPUT_ERROR);
        return false;
    }
    const uint32_t started = millis();
    const uint32_t timeout = static_cast<uint32_t>(
        (static_cast<uint64_t>(play_end - play_start) * 1000u) / RATE) + 400u;
    while (s_playing && millis() - started < timeout) delay(5);
    const bool completed = !s_playing;
    audio_mute();
    if (completed) diag_play_done();
    else diag_stage(DIAG_OUTPUT_ERROR);
    return completed;
}
