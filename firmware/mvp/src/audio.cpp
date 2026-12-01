#include "audio.h"
#include "db.h"
#include "board.h"
#include <Arduino.h>
#include <opus.h>
#include <esp_timer.h>
#include <driver/sigmadelta.h>
#include <soc/gpio_sig_map.h>
#include <esp_rom_gpio.h>
#include <esp_partition.h>
#include "diag.h"

#define CH SIGMADELTA_CHANNEL_0
#define RATE 16000
#define MAX_FRAMES 32
#define MAX_SAMPLES (960 * MAX_FRAMES)

static OpusDecoder *s_dec = nullptr;
static esp_timer_handle_t s_tmr = nullptr;
static bool s_tmr_on = false;
static bool s_locked = false;
static int16_t *s_pcm = nullptr;
static volatile int s_n = 0, s_i = 0, s_on = 0, s_skip = 0;
static volatile int s_shift = 10;   // 实测：8MHz 载波 + 降 12dB 最干净（原 8 会明显滋滋）
static int s_presc = 10;

static void isr(void *) {
    if (!s_on) { sigmadelta_set_duty(CH, 0); return; }
    if (s_skip > 0) { s_skip--; sigmadelta_set_duty(CH, 0); return; }
    int v = s_pcm[s_i] >> s_shift;
    if (v > 127) v = 127;
    if (v < -128) v = -128;
    sigmadelta_set_duty(CH, (int8_t)v);
    if (++s_i >= s_n) { s_on = 0; sigmadelta_set_duty(CH, 0); }
}

void audio_set(int prescaler, int shift) {
    s_presc = prescaler;
    s_shift = shift;
    sigmadelta_set_prescale(CH, prescaler);
}
int audio_level() { return s_shift; }

bool audio_init() {
    int err = 0;
    s_dec = opus_decoder_create(RATE, 1, &err);
    if (!s_dec) { diag_stage(41); return false; }
    s_pcm = (int16_t *)malloc(MAX_SAMPLES * sizeof(int16_t));
    if (!s_pcm) { diag_stage(42); return false; }

    sigmadelta_config_t cfg = {};
    cfg.channel = CH;
    cfg.sigmadelta_duty = 0;
    cfg.sigmadelta_prescale = 10;        // 80MHz / 10 = 8MHz 载波
    cfg.sigmadelta_gpio = PIN_AUD;
    if (sigmadelta_config(&cfg) != ESP_OK) { diag_stage(43); return false; }

    esp_timer_create_args_t a = {};
    a.callback = &isr;
    a.name = "spk";
    if (esp_timer_create(&a, &s_tmr) != ESP_OK) { diag_stage(44); return false; }
    diag_stage(45);   // 定时器创建成功
    if (esp_timer_start_periodic(s_tmr, 1000000 / RATE) != ESP_OK) { diag_stage(46); return false; }
    s_tmr_on = true;
    diag_audio((uint8_t)cfg.sigmadelta_prescale, (uint8_t)s_shift);
    return true;
}

// 把所有词的包都解一遍，返回坏词数，frames_bad 里是坏帧数
int audio_scan(int *words_bad, int *frames_bad) {
    int wb = 0, fb = 0, words = 0;
    int total = db_count();
    for (int i = 0; i < total; i++) {
        int nf = pack_frames(i);
        if (nf <= 0) continue;
        words++;
        bool bad = false;
        for (int k = 0; k < nf && k < MAX_FRAMES; k++) {
            const uint8_t *d = nullptr;
            int len = 0;
            if (!pack_frame(i, k, &d, &len)) { bad = true; fb++; break; }
            int n = opus_decode(s_dec, d, len, s_pcm, 960, 0);
            if (n <= 0) { bad = true; fb++; break; }
        }
        if (bad) wb++;
    }
    if (words_bad) *words_bad = wb;
    if (frames_bad) *frames_bad = fb;
    return words;
}

bool audio_busy() { return s_on; }

// flash 写期间必须停掉 16kHz 定时器：ISR 会调 sigmadelda_set_duty（在 flash 里），
// 缓存被关掉时执行 flash 代码会直接崩（Illegal instruction）。
void audio_lock() {
    if (s_tmr && s_tmr_on) { esp_timer_stop(s_tmr); s_tmr_on = false; s_locked = true; }
}
void audio_unlock() {
    if (s_tmr && s_locked) {
        if (esp_timer_start_periodic(s_tmr, 1000000 / RATE) == ESP_OK) s_tmr_on = true;
        s_locked = false;
    }
}

// n 声短促"嘀"，用来给测试片段编号
void audio_beep(int n) {
    if (n <= 0) return;
    digitalWrite(PIN_AMP_EN, HIGH);
    delay(8);
    for (int k = 0; k < n; k++) {
        int half = 500;              // 1kHz 方波半周期 500us
        for (int i = 0; i < 60; i++) {   // 60ms
            sigmadelta_set_duty(CH, 60);
            esp_rom_delay_us(half);
            sigmadelta_set_duty(CH, -60);
            esp_rom_delay_us(half);
        }
        sigmadelta_set_duty(CH, 0);
        delay(120);
    }
    digitalWrite(PIN_AMP_EN, LOW);
}

void audio_mute() {
    s_on = 0;
    s_i = 0;
    sigmadelta_set_duty(CH, 0);
    digitalWrite(PIN_AMP_EN, LOW);
}

bool audio_play(int idx) {
    int nf = pack_frames(idx);
    if (nf <= 0) return false;
    if (nf > MAX_FRAMES) nf = MAX_FRAMES;

    int total = 0;
    for (int k = 0; k < nf; k++) {
        const uint8_t *d = nullptr;
        int len = 0;
        if (!pack_frame(idx, k, &d, &len)) break;
        int n = opus_decode(s_dec, d, len, s_pcm + total, 960, 0);
        if (n <= 0) break;
        total += n;
    }
    if (total <= 0) return false;
    diag_stage(2);                       // 解完了

    diag_stage(1);                       // 开功放
    digitalWrite(PIN_AMP_EN, HIGH);
    delay(20);
    s_n = total;
    s_i = 0;
    s_skip = pack_skip();
    s_on = 1;
    while (s_on) delay(5);
    diag_stage(3);                       // 播完了
    digitalWrite(PIN_AMP_EN, LOW);
    return true;
}
