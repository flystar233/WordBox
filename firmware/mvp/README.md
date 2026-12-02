# 单词机 MVP 固件（CET4 + af_heart）

能装进口袋当单词机用的第一版：翻词、发音、深睡。菜单、统计、多书切换留给下一版。

## 怎么用

| 键 | 单词页短按 | 例句页短按 | 设置页短按 | 长按 |
|---|---|---|---|---|
| 上 | 上一个词 | 上一屏 | 切换自动读音 | 在单词页或例句页朗读 |
| 下 | 下一个词 | 下一屏 | 切换自动读音 | 在单词页或例句页朗读 |
| 菜单 | 看例句 | 返回单词 | 返回单词 | 进入设置；在设置页长按也可退出 |

例句页按义项显示释义、英文例句和中文译文。长内容分屏显示。自动读音默认开启，冷启动和翻词时朗读。唤醒、异常重启和关闭子页面时保持安静。设置保存在设备上。

- 松开所有按键后，60 秒内没有按键操作就自动深睡。唤醒后回到原词。
- 短按上键或菜单键可唤醒。松开唤醒键时不翻词、不发音。按住下键上电会进入下载模式。
- 深睡时 USB 断电，**烧固件前先按一下键唤醒**

## 编译和烧录

从仓库根目录生成例句包和字库，再编译、烧录。准备 [Inter 可变字体](https://github.com/google/fonts/tree/main/ofl/inter)和 [Fusion Pixel 12 px 比例宽简体中文 BDF](https://github.com/TakWolf/fusion-pixel-font/releases)。把命令中的路径换成本机路径。生成字库需要 Pillow。缺字时使用 Noto Sans SC，可用 `--noto` 指定字体路径。

```powershell
node tools/examplepack.js
python3 tools/fontpack.py --examples --inter "C:\Fonts\Inter.ttf" --fusion-bdf "C:\Fonts\fusion-pixel-12px-proportional-zh_hans.bdf"
cd firmware/mvp
pio run -e mvp
.\flash.ps1 -Port COM10
```

固件只有一个构建版本。烧录脚本会同时写入词库、读音包和例句包。例句包与生成的字库保存在本地构建目录。现有词库和读音包不用重做。

| 地址 | 内容 |
|---|---|
| 0x0 | 引导程序 |
| 0x8000 | 分区表 |
| 0x10000 | 固件 |
| 0x210000 | 词库 `data/db/cet4.bin` |
| 0x290000 | 读音包 `data/audio/pack/cet4_af_heart.bin` |
| 0x6A0000 | 例句包 `.pio/local/cet4.examples.bin` |

## 数据从哪来

| 文件 | 工具 | 说明 |
|---|---|---|
| `data/db/cet4.bin` | `node tools/dbpack.js cet4` | 词条二进制：头 20B + (n+1) 个 u32 索引 + 每条 `[len]词[len]音标[len]释义`；末尾 CRC 和读音包对账 |
| `firmware/mvp/src/font12.h` | `python tools/fontpack.py` | 12px 中文（释义），微软雅黑 |
| `firmware/mvp/src/font12l.h` | 同上 | 12px 音标（IPA），Segoe UI |
| `firmware/mvp/src/font20.h` | 同上 | 20px 英文（单词），微软雅黑粗 |
| `docs/screens/mvp-preview.png` | `python tools/preview_ui.py [序号]` | 用固件同一套字库渲染单词页，核对版式 |

词库或读音变了要重跑 `dbpack.js`；字符集变了要重跑 `fontpack.py`（`data/db/cet4.chars.txt` 是 dbpack 顺带导出的）。

## 音频

- libopus **1.1.2 定点版**将每个词解码成 16 kHz 单声道。每次播放前重置解码器，并跳过音包指定的开头采样。
- ESP32-C3 的硬件定时器以 64 kHz 更新 SDM（Sigma-Delta Modulation，Σ-Δ 调制）。每个 PCM 样本输出 4 次，量化余数留到下一次更新。默认峰值仍约为满幅的四分之一（−12 dB）。
- 播完后停止定时器，将 SDM 设为中点并关闭功放。定时器启动失败或播放超时时也会关闭功放。

## 复位诊断

按键和播放期间只在 RTC 保留内存里记阶段，不写诊断 Flash。重启后，固件把复位原因和上次运行的阶段追加到 `progress` 分区。完全掉电后，上次的阶段可能丢失。首次启动会替换旧格式的诊断日志，之后只在首扇区写满时清空。翻词时保存进度的 NVS 写入不受影响。

遇到复位后，先读诊断记录，再重新烧录。用项目烧录脚本所用的 esptool，把 `COM10` 换成设备的端口：

```powershell
$esp = "$env:USERPROFILE\.platformio\packages\tool-esptoolpy\esptool.py"
& "$env:USERPROFILE\.platformio\penv\Scripts\python.exe" $esp --port COM10 --before usb_reset --after no_reset read_flash 0x670000 0x1000 progress.bin
```

每条记录长 32 字节，包含 8 个小端 `uint32_t` 字段：`WCD2` 标记、记录类型、复位原因、阶段、从 0 开始的词序号、按键编号、参数 A 和参数 B。类型 `1` 是启动记录，A 是上次运行完成的播放次数，B 的位 0 为 `1` 时表示上次阶段有效，位 1～7 是唤醒原因，位 8～31 是唤醒引脚掩码（位 0 对应上键，位 1 对应菜单键）。类型 `2` 是音频扫描结果：A 是扫描词数，B 的高 16 位是坏词数，低 16 位是坏帧数。类型 `3` 是音频自检结果，A 和 B 分别表示两次播放是否完成（`1` 表示完成）。词序号 `0xFFFFFFFF` 表示没有对应词。按键编号 `60` 是上键，`61` 是菜单键，`62` 是下键。

播放阶段：`1` 开始读包和解码，`2` 解码结束，`3` 即将开启功放，`4` 开始输出音频，`5` 播完并关闭功放，`6` 没有可播放的音频。阶段 `7` 表示固件准备进入深睡。阶段 `8` 表示播放定时器出错或超时。阶段 `47` 表示唤醒配置失败，固件保持清醒。复位原因使用 ESP-IDF 的 `esp_reset_reason_t`，例如 `4` 是异常崩溃，`8` 是深睡唤醒，`9` 是欠压。

## 已知限制

- loopTask 栈必须是 32 KB（`-DARDUINO_LOOP_STACK_SIZE=32768`），opus 解码一帧就要十几 KB，默认 8 KB 会栈溢出
- 固件**不开 USB 串口**（`ARDUINO_USB_CDC_ON_BOOT=0`）：Arduino 的 HWCDC SOF tick 钩子在 flash 写入时会崩，正式版不需要串口日志；调试版加 `-DWC_DEBUG` 并**避开 NVS 写**
- 释义最多显示 3 行，超出的截断
- 只支持一本书（CET4）、一种音色（af_heart）
