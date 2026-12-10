#include "net.h"
#include "study_history.h"
#include <Arduino.h>
#include <DNSServer.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <WebServer.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_partition.h>
#include <esp_system.h>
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
constexpr uint32_t kMaxPacks = 24;              // 目录容量：16 + 24*24 = 592 B，一个扇区放得下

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

struct PackRef {
    char tag[8];
    uint32_t off, len, words;
};

constexpr uint32_t align_up(uint32_t v, uint32_t a) { return (v + a - 1u) & ~(a - 1u); }

// 读现有 WCAD 目录。旧目录损坏或条目越界时按“没有”处理，不会让后续擦写越界。
int read_dir(const esp_partition_t *part, PackRef *refs) {
    uint8_t h[16];
    if (esp_partition_read(part, 0, h, sizeof h) != ESP_OK || memcmp(h, "WCAD", 4) != 0) return 0;
    const int n = h[5];
    if (n <= 0 || n > static_cast<int>(kMaxPacks)) return 0;
    if (16u + 24u * static_cast<uint32_t>(n) > part->size) return 0;
    uint8_t r[24];
    int m = 0;
    for (int i = 0; i < n; ++i) {
        if (esp_partition_read(part, 16 + 24 * i, r, sizeof r) != ESP_OK) break;
        PackRef p{};
        memcpy(p.tag, r, 7);
        p.tag[7] = 0;
        p.off = rd32(r + 8);
        p.len = rd32(r + 12);
        p.words = rd32(r + 16);
        if (p.off < kPackOffset || p.len < 24 || p.off > part->size || p.len > part->size - p.off) continue;
        refs[m++] = p;
    }
    return m;
}

bool write_dir(const esp_partition_t *part, const PackRef *refs, int n) {
    uint8_t dir[16 + 24 * kMaxPacks] = {};
    memcpy(dir, "WCAD", 4);
    dir[4] = 1;
    dir[5] = static_cast<uint8_t>(n);
    for (int i = 0; i < n; ++i) {
        uint8_t *r = dir + 16 + 24 * i;
        strncpy(reinterpret_cast<char *>(r), refs[i].tag, 7);
        wr32(r + 8, refs[i].off);
        wr32(r + 12, refs[i].len);
        wr32(r + 16, refs[i].words);
    }
    // 目录只有一个扇区，最后一步擦写；在此之前旧目录一直可用。
    if (esp_partition_erase_range(part, 0, kAudioSector) != ESP_OK) return false;
    return esp_partition_write(part, 0, dir, sizeof dir) == ESP_OK;
}

// 按 64 KiB 块优先的方式擦除 [from, to)，from/to 都对齐到 4 KiB 扇区。
bool erase_range(const esp_partition_t *part, uint32_t from, uint32_t to, CancelFn cancel) {
    from &= ~(kAudioSector - 1u);
    to = align_up(to, kAudioSector);
    if (to > part->size) to = part->size;
    while (from < to) {
        if (cancel && cancel()) return false;
        uint32_t step = to - from;
        const uint32_t rem = from & (kEraseBlock - 1u);
        if (rem) {
            const uint32_t to_align = kEraseBlock - rem;
            if (step > to_align) step = to_align;
        } else if (step > 4u * kEraseBlock) {
            step = 4u * kEraseBlock;
        }
        if (esp_partition_erase_range(part, from, step) != ESP_OK) return false;
        from += step;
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

bool run_portal(StatusFn on_status, CancelFn should_cancel, bool time_only) {
    WifiGuard guard;
    Config cfg{};
    String scan_html;
    if (!time_only) {
        load_config(cfg);
        if (on_status) on_status("Wi-Fi 配网", "正在扫描附近网络...", 0, 0);
        WiFi.mode(WIFI_AP_STA);
        WiFi.disconnect(true, false);
        const int nscan = WiFi.scanNetworks(false, false, false, 200);
        for (int i = 0; i < nscan && i < 12; ++i) {
            const String ss = WiFi.SSID(i);
            if (!ss.length()) continue;
            const String esc = html_escape(ss);
            scan_html += "<button type=\"button\" class=\"net\" onclick=\"document.getElementById('s').value=this.dataset.s\" data-s=\"" +
                         esc + "\">" + esc + " <span>" + String(WiFi.RSSI(i)) + " dBm</span></button>";
        }
        WiFi.scanDelete();
    }

    WiFi.mode(WIFI_AP);
    if (!WiFi.softAP(kApSsid)) return false;
    delay(100);
    const IPAddress ip = WiFi.softAPIP();

    DNSServer dns;
    dns.start(53, "*", ip);
    WebServer server(80);
    bool saved = false;
    const String clock_token(esp_random(), HEX);
    uint32_t last_active = millis();

    auto send_page = [&](const String &notice) {
        if (time_only) {
            String html = F("<!doctype html><html lang='zh-CN'><meta charset='utf-8'>"
                "<meta name='viewport' content='width=device-width,initial-scale=1'><title>词匣 校准时间</title>"
                "<body style='max-width:28em;margin:3em auto;padding:0 16px;background:#faf9f5;color:#24231f;font:16px sans-serif'>"
                "<h1>校准时间</h1><p>把这台手机的当前时间发送给词匣。</p>");
            if (notice.length()) html += "<p role='status'>" + html_escape(notice) + "</p>";
            html += F("<form method='POST' action='/clock' onsubmit='this.elements.seconds.value=Math.floor(Date.now()/1000)'>"
                      "<input type='hidden' name='seconds'><input type='hidden' name='token' value='");
            html += clock_token;
            html += F("'><button style='font:inherit;padding:.65em 1em' type='submit'>使用手机时间</button></form></body></html>");
            server.sendHeader("Cache-Control", "no-store");
            server.send(200, "text/html; charset=utf-8", html);
            return;
        }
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
        if (time_only) { server.send(404); return; }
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
    server.on("/clock", HTTP_POST, [&]() {
        if (!time_only || server.arg("token") != clock_token) { server.send(403); return; }
        last_active = millis();
        const String text = server.arg("seconds");
        uint64_t seconds = 0;
        bool digits = text.length() == 10;
        for (unsigned i = 0; digits && i < text.length(); ++i) {
            const char digit = text[i];
            digits = digit >= '0' && digit <= '9';
            if (digits) seconds = seconds * 10 + static_cast<unsigned>(digit - '0');
        }
        if (!digits || seconds > UINT32_MAX || !study_history::calibrate(static_cast<uint32_t>(seconds))) {
            send_page("手机时间无效，请检查系统时间后重试。");
            return;
        }
        saved = true;
        server.send(200, "text/html; charset=utf-8",
                    "<!doctype html><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                    "<h1>时间已校准</h1><p>词匣会关闭热点。以后每次评分都会记录校准后的时间。</p>");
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

    // 放不下的单包在下载前就拒绝；装不下多个包时会清空旧读音后重来，不会写到分区外。
    const int content_len = http.getSize();
    if (content_len > 0 && (content_len < 24 || static_cast<uint32_t>(content_len) > part->size - kPackOffset)) {
        set_err(err, err_cap, content_len < 24 ? "读音包损坏" : "读音包超出分区容量");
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

    // 其它书的读音尽量保留：能追加就追加；同名旧包原位覆盖；实在放不下才清空整个读音区。
    const uint32_t expected_total = content_len > 0 ? static_cast<uint32_t>(content_len) : 0u;
    PackRef refs[kMaxPacks];
    int nrefs = read_dir(part, refs);
    int same = -1;
    for (int i = 0; i < nrefs; ++i) {
        if (strncmp(refs[i].tag, tag, 7) == 0) { same = i; break; }
    }

    uint32_t write_base = kPackOffset;
    bool clear_all = false;
    if (!expected_total) {
        clear_all = true;                       // 长度未知（分块传输），只能整区重写
    } else {
        const uint32_t need = align_up(expected_total, kAudioSector);
        // 原位覆盖只能动这本书自己的区域：擦除按 4 KiB 对齐，不能压到相邻的包。
        bool inplace = false;
        if (same >= 0) {
            const uint32_t lo = align_up(refs[same].off, kAudioSector);
            const uint32_t hi = lo + need;
            inplace = lo >= refs[same].off && hi >= lo && hi <= part->size;
            for (int i = 0; inplace && i < nrefs; ++i) {
                if (i == same) continue;
                const uint32_t o = refs[i].off;
                if (o + refs[i].len > lo && o < hi) inplace = false;
            }
        }
        if (inplace) {
            write_base = align_up(refs[same].off, kAudioSector);
        } else {
            uint32_t tail = kPackOffset;
            for (int i = 0; i < nrefs; ++i) {
                const uint32_t end = align_up(refs[i].off + refs[i].len, kAudioSector);
                if (end > tail) tail = end;
            }
            const int keep = nrefs - (same >= 0 ? 1 : 0);
            if (keep + 1 <= static_cast<int>(kMaxPacks) && tail + need <= part->size) {
                write_base = tail;              // 追加到末尾，其它书不动
            } else {
                clear_all = true;               // 真的放不下，清空旧读音腾空间
            }
        }
    }

    if (clear_all) {
        write_base = kPackOffset;
        // 先把目录清空再擦包体：中途断电最多是“没有读音”，不会指向半截数据。
        if (nrefs && !write_dir(part, refs, 0)) {
            free(rxbuf);
            http.end();
            set_err(err, err_cap, "擦除分区失败");
            return false;
        }
        nrefs = 0;
    } else if (same >= 0) {
        // 原位覆盖前先把这本书摘出目录，中途失败只影响这一本。
        for (int i = same; i + 1 < nrefs; ++i) refs[i] = refs[i + 1];
        --nrefs;
        if (!write_dir(part, refs, nrefs)) {
            free(rxbuf);
            http.end();
            set_err(err, err_cap, "写入目录失败");
            return false;
        }
    }

    uint32_t erased_end = write_base;
    auto ensure_erased = [&](uint32_t end_off) -> bool {
        if (end_off <= erased_end) return true;
        const uint32_t to = align_up(end_off, kAudioSector);
        if (!erase_range(part, erased_end, to, should_cancel)) {
            set_err(err, err_cap, (should_cancel && should_cancel()) ? "已取消" : "擦除分区失败");
            return false;
        }
        erased_end = to;
        return true;
    };

    if (expected_total) {
        if (on_status) on_status("正在准备空间", tag, 0, expected_total);
        if (!ensure_erased(write_base + expected_total)) {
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
        if (written + buffered > part->size - write_base) {
            set_err(err, err_cap, "超出读音分区空间");
            return false;
        }
        const uint32_t dst = write_base + written;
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

    // 全部写完后才把新包登记进目录；这一步失败，旧目录仍然可用。
    PackRef &slot = refs[nrefs];
    memset(&slot, 0, sizeof slot);
    strncpy(slot.tag, tag, 7);
    slot.off = write_base;
    slot.len = written;
    slot.words = expected_words;
    if (!write_dir(part, refs, nrefs + 1)) {
        set_err(err, err_cap, "写入目录失败");
        return false;
    }
    if (on_status) on_status("下载完成", tag, written, written);
    return true;
}
}  // namespace net
