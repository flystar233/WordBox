# 单词机 MVP 固件（CET4 + af_heart）

能装进口袋当单词机用的第一版：翻词、发音、深睡。菜单、统计、多书切换留给下一版。

## 怎么用

| 键 | 短按 | 长按 |
|---|---|---|
| 上 | 上一个词 | 朗读 |
| 下 | 下一个词 | 朗读 |
| 菜单 | 朗读 | **深睡**（只能按上/菜单唤醒；按住下上电会进下载模式） |

- 60 秒不动自动深睡；进度存 NVS，唤醒回到原词。唤醒键松手时不翻词、不发音。
- 深睡时 USB 断电，**烧固件前先按一下键唤醒**

## 编译和烧录

```powershell
cd firmware/mvp
pio run -e mvp                 # 编
.\flash.ps1 -Port COM10        # 烧：bootloader + 分区表 + 固件 + 词库 + 读音包
```

`flash.ps1` 用 `esptool --before usb_reset` 进下载模式，然后按分区偏移写四样东西：

| 地址 | 内容 |
|---|---|
| 0x0 | bootloader |
| 0x8000 | 分区表 |
| 0x10000 | 固件 |
| 0x210000 | 词库 `data/db/cet4.bin` |
| 0x290000 | 读音包 `data/audio/pack/cet4_af_heart.bin` |

分区表见 `partitions.csv`：app 2MB / words 512KB / audio 3.875MB / progress 128KB / coredump 64KB。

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
