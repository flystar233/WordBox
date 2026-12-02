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
constexpr int OUTPUT_RATE = 4 * RATE;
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
int s_shift = 9;   // 默认 -6dB；实际值由 main 从 NVS 读出来再 audio_set
volatile int s_end = 0, s_pos = 0;
volatile bool s_playing = false;
int s_phase = 0, s_error = 0;
constexpr int kSpeed = 9;   // 0.9 倍速，听感更从容（10 = 原速）

inline __attribute__((always_inline)) void write_duty(int duty) {
    // RMW 保留同一寄存器中的分频值。
    auto &reg = static_cast<volatile gpio_sd_dev_t &>(SIGMADELTA).channel[CHANNEL].val;
    reg = (reg & ~0xffu) | static_cast<uint8_t>(duty);
}

bool IRAM_ATTR output_sample(void *) {
    if (!s_playing) return false;
    const int pos = s_pos;
    if (pos == s_end) {
        write_duty(0);
        s_playing = false;
        return false;
    }

    // 每个 PCM 样本输出四次。保留本次量化余数给下次，避免持续截掉低位。
    // 加半档取整，使残差围绕零分布。计算只用整数，寄存器访问不调用 Flash 代码。
    const int step = 1 << s_shift;
    const int input = s_pcm[pos] + s_error;
    const int rounded = (input + (step >> 1)) >> s_shift;
    const int duty = rounded > 127 ? 127 : rounded < -128 ? -128 : rounded;
    s_error = (duty == rounded) ? input - duty * step : 0;
    write_duty(duty);
    // 变调不变速会麻烦，这里用「每个样本多放几次」实现整体放慢：speed=9 就是 0.9 倍速
    s_phase += kSpeed;
    if (s_phase >= 10 * (OUTPUT_RATE / RATE)) {
        s_phase -= 10 * (OUTPUT_RATE / RATE);
        s_pos = pos + 1;
    }
    return false;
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
    if (s_playing || prescaler < 1 || prescaler > 255 || shift < 8 || shift > 15) return;
    sigmadelta_set_prescale(CHANNEL, prescaler);
    s_shift = shift;
}

bool audio_init() {
    int err = 0;
    s_dec = opus_decoder_create(RATE, 1, &err);
    if (!s_dec) { diag_stage(41); return false; }
    s_pcm = static_cast<int16_t *>(malloc(MAX_SAMPLES * sizeof(int16_t)));
    if (!s_pcm) { diag_stage(42); return false; }

    sigmadelta_config_t cfg = {};
    cfg.channel = CHANNEL;
    cfg.sigmadelta_duty = 0;
    cfg.sigmadelta_prescale = 5;      // 80MHz/5 = 16MHz 载波（实测比 8MHz 干净）
    cfg.sigmadelta_gpio = PIN_AUD;
    if (sigmadelta_config(&cfg) != ESP_OK) { diag_stage(43); return false; }

    timer_config_t timer = {};
    timer.alarm_en = TIMER_ALARM_EN;
    timer.counter_en = TIMER_PAUSE;
    timer.counter_dir = TIMER_COUNT_UP;
    timer.intr_type = TIMER_INTR_LEVEL;
    timer.auto_reload = TIMER_AUTORELOAD_EN;
    timer.divider = TIMER_DIVIDER;
    timer.clk_src = TIMER_SRC_CLK_APB;
    if (timer_init(TIMER_GROUP, TIMER_INDEX, &timer) != ESP_OK ||
        timer_set_counter_value(TIMER_GROUP, TIMER_INDEX, 0) != ESP_OK ||
        timer_set_alarm_value(TIMER_GROUP, TIMER_INDEX, TIMER_CLOCK / TIMER_DIVIDER / OUTPUT_RATE) != ESP_OK ||
        timer_isr_callback_add(TIMER_GROUP, TIMER_INDEX, output_sample, nullptr, 0) != ESP_OK) {
        diag_stage(44);
        return false;
    }
    s_ready = true;
    diag_stage(45);
    return true;
}

int audio_scan(int *words_bad, int *frames_bad) {
    int bad = 0, bad_frames = 0, words = 0;
    for (int i = 0; i < db_count(); i++) {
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

    const int skip = pack_skip();
    s_pos = skip;
    s_end = end;
    s_phase = s_error = 0;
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
    const uint32_t timeout = (end - skip) * 1000u / RATE + 250;
    while (s_playing && millis() - started < timeout) delay(5);
    const bool completed = !s_playing;
    audio_mute();
    if (completed) diag_play_done();
    else diag_stage(DIAG_OUTPUT_ERROR);
    return completed;
}
