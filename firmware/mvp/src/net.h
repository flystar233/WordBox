// Wi-Fi 手机热点配网与按书流式下载读音包（仅在联网时开启 Wi-Fi，结束后立刻关闭）。
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace net {
struct Config {
    char ssid[33];
    char pass[65];
    char base_url[192];  // 基础地址（如 https://host/pack 或含 {tag} 模板）
};

bool load_config(Config &out);
bool save_config(const Config &cfg);
bool has_config();

using StatusFn = void (*)(const char *title, const char *detail, uint32_t done, uint32_t total);
using CancelFn = bool (*)();

// 启动 AP 热点 WordCard-Setup (192.168.4.1) 供手机配网；保存成功返回 true，取消或超时返回 false。
bool run_portal(StatusFn on_status, CancelFn should_cancel, bool time_only = false);

// 连接 Wi-Fi 按语言后缀下载 <tag>_ava_celt20.bin / <tag>_nanami_celt20.bin（404 时自动回退 celt14 / <tag>.bin）并原子替换 audio 分区。
bool download_audio(const char *tag, uint8_t lang, uint32_t expected_words, StatusFn on_status,
                    CancelFn should_cancel, char *err, size_t err_cap);
}
