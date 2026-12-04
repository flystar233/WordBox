#include "net.h"
#include <Arduino.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_partition.h>
#include <stdlib.h>
#include <string.h>

#if defined(__has_include)
#if __has_include("net_defaults.h")
#include "net_defaults.h"
#endif
#endif
#ifndef WC_DEFAULT_AUDIO_URL
#define WC_DEFAULT_AUDIO_URL ""
#endif

namespace net {
namespace {
constexpr const char *kPrefNs = "wifi";
constexpr const char *kApSsid = "WordCard-Setup";
constexpr uint32_t kPortalTimeoutMs = 180000u;  // 3 分钟无保存自动关热点
constexpr uint32_t kWifiConnectMs = 15000u;
constexpr uint32_t kAudioSector = 4096u;
constexpr uint32_t kEraseBlock = 65536u;        // W25Q128 64 KiB 块擦除比 4 KiB 扇区擦快 5 倍以上
constexpr uint32_t kRxBufSize = 16384u;         // 16 KiB 流式接收缓冲，匹配 mbedTLS record 尺寸
constexpr uint32_t kPackOffset = 0x1000u;       // 第 0 扇区放 WCAD 目录头，第 1 扇区起放 WCAU 包体

uint32_t rd32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}

void wr32(uint8_t *p, uint32_t v) {
    p[0] = v & 0xFFu;
    p[1] = (v >> 8) & 0xFFu;
    p[2] = (v >> 16) & 0xFFu;
    p[3] = (v >> 24) & 0xFFu;
}

void wifi_shutdown() {
    WiFi.softAPdisconnect(true);
    WiFi.disconnect(true, false);
    WiFi.mode(WIFI_OFF);
    delay(30);
}

void set_err(char *err, size_t cap, const char *msg) {
    if (err && cap) snprintf(err, cap, "%s", msg);
}

String html_escape(const String &s) {
    String out;
    out.reserve(s.length() + 8);
    for (size_t i = 0; i < s.length(); ++i) {
        const char c = s[i];
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '"') out += "&quot;";
        else out += c;
    }
    return out;
}

String join_url(const char *base_url, const char *filename) {
    String base(base_url);
    base.trim();
    while (base.endsWith("/")) base.remove(base.length() - 1);
    return base + "/" + String(filename);
}

int build_candidates(const char *base_url, const char *tag, uint8_t lang, String out[3]) {
    String base(base_url);
    base.trim();
    if (base.indexOf("{tag}") >= 0) {
        base.replace("{tag}", tag);
        out[0] = base;
        return 1;
    }
    int n = 0;
    if (lang == 1) {
        out[n++] = join_url(base_url, (String(tag) + "_nanami_celt20.bin").c_str());
        out[n++] = join_url(base_url, (String(tag) + ".bin").c_str());
    } else {
        out[n++] = join_url(base_url, (String(tag) + "_ava_celt20.bin").c_str());
        out[n++] = join_url(base_url, (String(tag) + "_ava_celt14.bin").c_str());
        out[n++] = join_url(base_url, (String(tag) + ".bin").c_str());
    }
    return n;
}

bool read_exact(WiFiClient *stream, uint8_t *dst, size_t want, CancelFn should_cancel, uint32_t timeout_ms) {
    size_t got = 0;
    uint32_t last_rx = millis();
    while (got < want) {
        if (should_cancel && should_cancel()) return false;
        const int avail = stream->available();
        if (avail > 0) {
            const size_t n = static_cast<size_t>(avail) < (want - got) ? static_cast<size_t>(avail) : (want - got);
            const int r = stream->readBytes(dst + got, n);
            if (r > 0) {
                got += static_cast<size_t>(r);
                last_rx = millis();
                continue;
            }
        }
        if (!stream->connected() && stream->available() <= 0) return false;
        if (millis() - last_rx >= timeout_ms) return false;
        delay(4);
    }
    return true;
}

struct WifiGuard {
    ~WifiGuard() { wifi_shutdown(); }
};
}  // namespace

bool load_config(Config &out) {
    memset(&out, 0, sizeof out);
    Preferences p;
    if (p.begin(kPrefNs, true)) {
        p.getString("ssid", out.ssid, sizeof out.ssid);
        p.getString("pass", out.pass, sizeof out.pass);
        p.getString("url", out.base_url, sizeof out.base_url);
        p.end();
    }
    if (!out.base_url[0] && WC_DEFAULT_AUDIO_URL[0]) {
        snprintf(out.base_url, sizeof out.base_url, "%s", WC_DEFAULT_AUDIO_URL);
    }
    return out.ssid[0] != '\0' && out.base_url[0] != '\0';
}

bool save_config(const Config &cfg) {
    Preferences p;
    if (!p.begin(kPrefNs, false)) return false;
    p.putString("ssid", cfg.ssid);
    p.putString("pass", cfg.pass);
    p.putString("url", cfg.base_url);
    p.end();
    return true;
}

bool has_config() {
    Config c{};
    return load_config(c);
}

bool run_portal(StatusFn on_status, CancelFn should_cancel) {
    WifiGuard guard;
    Config cfg{};
    load_config(cfg);

    if (on_status) on_status("Wi-Fi 配网", "正在扫描附近网络...", 0, 0);
    WiFi.mode(WIFI_AP_STA);
    WiFi.disconnect(true, false);
    const int nscan = WiFi.scanNetworks(false, false, false, 200);
    String scan_html;
    for (int i = 0; i < nscan && i < 12; ++i) {
        const String ss = WiFi.SSID(i);
        if (!ss.length()) continue;
        const String esc = html_escape(ss);
        scan_html += "<button type=\"button\" class=\"net\" onclick=\"document.getElementById('s').value=this.dataset.s\" data-s=\"" +
                     esc + "\">" + esc + " <span>" + String(WiFi.RSSI(i)) + " dBm</span></button>";
    }
    WiFi.scanDelete();

    WiFi.mode(WIFI_AP);
    if (!WiFi.softAP(kApSsid)) return false;
    delay(100);
    const IPAddress ip = WiFi.softAPIP();

    DNSServer dns;
    dns.start(53, "*", ip);
    WebServer server(80);
    bool saved = false;
    uint32_t last_active = millis();

    auto send_page = [&](const String &notice) {
        String html = F(
            "<!doctype html><html lang='zh-CN'><head><meta charset='utf-8'>"
            "<meta name='viewport' content='width=device-width,initial-scale=1'>"
            "<title>单词机 Wi-Fi 配网</title><style>"
            "body{font-family:-apple-system,sans-serif;max-width:440px;margin:20px auto;padding:0 16px;background:#f4f5f7;color:#141a20}"
            "h2{margin:0 0 8px;font-size:20px}p{color:#556270;font-size:13px;margin:0 0 14px}"
            ".card{background:#fff;border-radius:12px;padding:16px;border:1px solid #d8dfe6}"
            "label{display:block;font-size:13px;font-weight:600;margin:12px 0 4px}"
            "input{width:100%;box-sizing:border-box;padding:10px;border:1px solid #c5cfd8;border-radius:8px;font-size:14px}"
            ".submit{margin-top:16px;width:100%;padding:11px;border:none;border-radius:8px;background:#141a20;color:#fff;font-size:15px;font-weight:600}"
            ".nets{display:flex;flex-wrap:wrap;gap:6px;margin-top:6px}"
            ".net{padding:5px 9px;border:1px solid #d0d8e0;border-radius:99px;background:#f7f9fb;font-size:12px}"
            ".net span{color:#687786}.msg{padding:10px;border-radius:8px;background:#e6f5f2;color:#0b6b63;font-size:13px;margin-bottom:12px}"
            "</style></head><body><h2>单词机 Wi-Fi 配网</h2>"
            "<p>配置完成后，切换到无读音词书时可联网下载读音包。</p><div class='card'>");
        if (notice.length()) html += "<div class='msg'>" + html_escape(notice) + "</div>";
        html += F("<form method='POST' action='/save'><label>Wi-Fi 名称（2.4 GHz）</label><input id='s' name='ssid' required maxlength='32' value='");
        html += html_escape(String(cfg.ssid));
        html += F("'>");
        if (scan_html.length()) html += "<div class='nets'>" + scan_html + "</div>";
        html += F("<label>Wi-Fi 密码（开放网络留空）</label><input name='pass' type='password' maxlength='64' value='");
        html += html_escape(String(cfg.pass));
        html += F("'><label>读音包地址（留空用默认地址）</label><input name='url' maxlength='190' placeholder='留空使用默认地址' value='");
        html += html_escape(String(cfg.base_url));
        html += F("'><p style='margin-top:6px'>留空将自动使用固件内置默认地址，也可填写自定义目录或含 <code>{tag}</code> 模板。</p>"
                  "<button class='submit' type='submit'>保存并退出配网</button></form></div></body></html>");
        server.send(200, "text/html; charset=utf-8", html);
    };

    server.on("/", HTTP_GET, [&]() {
        last_active = millis();
        send_page("");
    });
    server.on("/save", HTTP_POST, [&]() {
        last_active = millis();
        const String ss = server.arg("ssid");
        const String pw = server.arg("pass");
        String url = server.arg("url");
        url.trim();
        if (!url.length() && WC_DEFAULT_AUDIO_URL[0]) url = WC_DEFAULT_AUDIO_URL;
        if (!ss.length() || !url.length() || (!url.startsWith("http://") && !url.startsWith("https://"))) {
            send_page("请填写 Wi-Fi 名称与有效的读音包地址（http:// 或 https:// 开头）。");
            return;
        }
        Config next{};
        snprintf(next.ssid, sizeof next.ssid, "%s", ss.c_str());
        snprintf(next.pass, sizeof next.pass, "%s", pw.c_str());
        snprintf(next.base_url, sizeof next.base_url, "%s", url.c_str());
        if (!save_config(next)) {
            send_page("保存 NVS 失败，请重试。");
            return;
        }
        cfg = next;
        saved = true;
        server.send(200, "text/html; charset=utf-8",
                    "<!doctype html><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                    "<body style='font-family:sans-serif;padding:32px;text-align:center'><h3>已保存</h3>"
                    "<p>单词机即将关闭热点并返回，可切回浏览器外继续使用。</p></body>");
    });
    server.onNotFound([&]() {
        last_active = millis();
        server.sendHeader("Location", String("http://") + ip.toString() + "/", true);
        server.send(302, "text/plain", "");
    });
    server.begin();

    if (on_status) on_status("热点: WordCard-Setup", "手机连接后打开 192.168.4.1", 0, 0);
    while (!saved && millis() - last_active < kPortalTimeoutMs) {
        if (should_cancel && should_cancel()) break;
        dns.processNextRequest();
        server.handleClient();
        delay(5);
    }
    if (saved) {
        const uint32_t done_t = millis();
        while (millis() - done_t < 350u) {
            server.handleClient();
            delay(5);
        }
    }
    server.stop();
    dns.stop();
    return saved;
}

bool download_audio(const char *tag, uint8_t lang, uint32_t expected_words, StatusFn on_status,
                    CancelFn should_cancel, char *err, size_t err_cap) {
    WifiGuard guard;
    set_err(err, err_cap, "");
    if (!tag || !*tag || !expected_words) {
        set_err(err, err_cap, "词书参数无效");
        return false;
    }
    Config cfg{};
    if (!load_config(cfg)) {
        set_err(err, err_cap, "未配置 Wi-Fi");
        return false;
    }
    const esp_partition_t *part =
        esp_partition_find_first(ESP_PARTITION_TYPE_DATA, static_cast<esp_partition_subtype_t>(0x44), "audio");
    if (!part || part->size <= kPackOffset + kAudioSector) {
        set_err(err, err_cap, "找不到读音分区");
        return false;
    }
    const uint32_t max_len = part->size - kPackOffset;

    if (on_status) on_status("正在连接 Wi-Fi", cfg.ssid, 0, 0);
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(false);                       // 禁用 Modem Sleep，显著提高 TCP/HTTPS 吞吐
    WiFi.setAutoReconnect(false);
    WiFi.begin(cfg.ssid, cfg.pass);
    const uint32_t t_conn = millis();
    while (WiFi.status() != WL_CONNECTED) {
        if (should_cancel && should_cancel()) {
            set_err(err, err_cap, "已取消");
            return false;
        }
        if (millis() - t_conn >= kWifiConnectMs) {
            set_err(err, err_cap, "连接 Wi-Fi 超时");
            return false;
        }
        delay(50);
    }

    String urls[3];
    const int n_urls = build_candidates(cfg.base_url, tag, lang, urls);
    if (on_status) on_status("正在请求读音包", tag, 0, 0);

    HTTPClient http;
    WiFiClient plain_client;
    WiFiClientSecure tls_client;
    int code = 0;
    for (int u = 0; u < n_urls; ++u) {
        if (should_cancel && should_cancel()) {
            set_err(err, err_cap, "已取消");
            return false;
        }
        const String &url = urls[u];
        const bool is_https = url.startsWith("https://");
        bool began = false;
        if (is_https) {
            tls_client.setInsecure();
            tls_client.setTimeout(15);
            began = http.begin(tls_client, url);
        } else {
            plain_client.setTimeout(15);
            began = http.begin(plain_client, url);
        }
        if (!began) {
            set_err(err, err_cap, "读音地址无效");
            return false;
        }
        http.setFollowRedirects(HTTPC_FORCE_FOLLOW_REDIRECTS);
        http.setTimeout(15000);
        code = http.GET();
        if (code == HTTP_CODE_OK) break;
        http.end();
        if (code != 404) break;
    }
    if (code != HTTP_CODE_OK) {
        char msg[48];
        if (code == 404) snprintf(msg, sizeof msg, "找不到读音包(404)");
        else snprintf(msg, sizeof msg, "下载失败(HTTP %d)", code);
        set_err(err, err_cap, msg);
        return false;
    }

    const int content_len = http.getSize();
    if (content_len > 0 && (content_len < 24 || static_cast<uint32_t>(content_len) > max_len)) {
        set_err(err, err_cap, content_len < 24 ? "读音包损坏" : "超出读音分区空间");
        http.end();
        return false;
    }

    auto *rxbuf = static_cast<uint8_t *>(malloc(kRxBufSize));
    if (!rxbuf) {
        set_err(err, err_cap, "内存不足");
        http.end();
        return false;
    }

    WiFiClient *stream = http.getStreamPtr();
    stream->setNoDelay(true);
    // 先读取并校验前 20 字节 WCAU 包头，校验失败时不擦除旧读音。
    if (!read_exact(stream, rxbuf, 20, should_cancel, 15000u)) {
        free(rxbuf);
        http.end();
        set_err(err, err_cap, (should_cancel && should_cancel()) ? "已取消" : "读取包头失败");
        return false;
    }
    if (memcmp(rxbuf, "WCAU", 4) != 0 || rd32(rxbuf + 12) != expected_words) {
        free(rxbuf);
        http.end();
        set_err(err, err_cap, "读音包格式不匹配");
        return false;
    }

    // 校验通过后清除旧 WCAD 目录头，并按大块预擦除目标范围（触发 64 KiB Block Erase）。
    if (esp_partition_erase_range(part, 0, kAudioSector) != ESP_OK) {
        free(rxbuf);
        http.end();
        set_err(err, err_cap, "擦除分区失败");
        return false;
    }

    const uint32_t expected_total = content_len > 0 ? static_cast<uint32_t>(content_len) : 0u;
    uint32_t erased_end = kPackOffset;
    auto ensure_erased = [&](uint32_t end_off) -> bool {
        if (end_off <= erased_end) return true;
        // 优先对齐到 64 KiB 块边界，让 Flash 走快速 64 KiB 块擦除而非逐个 4 KiB 扇区擦除。
        uint32_t target = (end_off + kAudioSector - 1u) & ~(kAudioSector - 1u);
        if (expected_total) {
            const uint32_t full = (kPackOffset + expected_total + kAudioSector - 1u) & ~(kAudioSector - 1u);
            if (target < full) target = full;
        } else {
            const uint32_t blk = (end_off + kEraseBlock - 1u) & ~(kEraseBlock - 1u);
            if (blk > target) target = blk;
        }
        if (target > part->size) target = part->size;
        while (erased_end < target) {
            if (should_cancel && should_cancel()) {
                set_err(err, err_cap, "已取消");
                return false;
            }
            // 首段先对齐到 64 KiB 边界，之后按 256 KiB 分段，让 W25Q128 全程走 64 KiB 块擦除。
            uint32_t step = target - erased_end;
            const uint32_t rem64 = erased_end & (kEraseBlock - 1u);
            if (rem64) {
                const uint32_t to_align = kEraseBlock - rem64;
                if (step > to_align) step = to_align;
            } else if (step > 4u * kEraseBlock) {
                step = 4u * kEraseBlock;
            }
            if (esp_partition_erase_range(part, erased_end, step) != ESP_OK) {
                set_err(err, err_cap, "擦除分区失败");
                return false;
            }
            erased_end += step;
        }
        return true;
    };

    if (expected_total) {
        if (on_status) on_status("正在准备空间", tag, 0, expected_total);
        if (!ensure_erased(kPackOffset + expected_total)) {
            free(rxbuf);
            http.end();
            return false;
        }
    }

    uint32_t written = 0;
    size_t buffered = 20;
    uint32_t last_rx = millis(), last_ui = 0;
    bool ok = true;

    auto flush_buf = [&]() -> bool {
        if (!buffered) return true;
        if (written + buffered > max_len) {
            set_err(err, err_cap, "超出读音分区空间");
            return false;
        }
        const uint32_t dst = kPackOffset + written;
        if (!ensure_erased(dst + static_cast<uint32_t>(buffered))) return false;
        if (esp_partition_write(part, dst, rxbuf, buffered) != ESP_OK) {
            set_err(err, err_cap, "写入 Flash 失败");
            return false;
        }
        written += static_cast<uint32_t>(buffered);
        buffered = 0;
        return true;
    };

    while (ok) {
        if (should_cancel && should_cancel()) {
            set_err(err, err_cap, "已取消");
            ok = false;
            break;
        }
        if (expected_total && written + buffered >= expected_total) break;
        size_t room = kRxBufSize - buffered;
        if (expected_total) {
            const uint32_t left = expected_total - (written + static_cast<uint32_t>(buffered));
            if (left < room) room = left;
        }
        const int r = stream->read(rxbuf + buffered, room);
        if (r > 0) {
            buffered += static_cast<size_t>(r);
            last_rx = millis();
            if (buffered == kRxBufSize) {
                if (!flush_buf()) { ok = false; break; }
                const uint32_t now = millis();
                if (on_status && (now - last_ui >= 500u || (expected_total && written == expected_total))) {
                    last_ui = now;
                    on_status("正在下载读音", tag, written, expected_total);
                }
            }
            continue;
        }
        if (!stream->connected() && stream->available() <= 0) break;
        if (millis() - last_rx >= 15000u) {
            set_err(err, err_cap, "下载连接超时");
            ok = false;
            break;
        }
        delay(1);
    }

    if (ok && buffered && !flush_buf()) ok = false;
    free(rxbuf);
    http.end();

    if (ok && (written < 24 || (expected_total && written != expected_total))) {
        set_err(err, err_cap, "下载中断不完整");
        ok = false;
    }
    if (!ok) return false;

    // 全部写完后，原子写入第 0 扇区的 WCAD 目录头（单条记录，指向 0x1000）。
    uint8_t dir[40] = {};
    memcpy(dir, "WCAD", 4);
    dir[4] = 1;
    dir[5] = 1;
    strncpy(reinterpret_cast<char *>(dir + 16), tag, 7);
    wr32(dir + 24, kPackOffset);
    wr32(dir + 28, written);
    wr32(dir + 32, expected_words);
    if (esp_partition_write(part, 0, dir, sizeof dir) != ESP_OK) {
        set_err(err, err_cap, "写入目录失败");
        return false;
    }
    if (on_status) on_status("下载完成", tag, written, written);
    return true;
}
}  // namespace net
