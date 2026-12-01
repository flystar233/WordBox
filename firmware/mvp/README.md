# 单词机 MVP 固件（CET4 + af_heart）

能装进口袋当单词机用的第一版：翻词、发音、深睡。菜单、统计、多书切换留给下一版。

## 怎么用

| 键 | 短按 | 长按 |
|---|---|---|
| 上 | 上一个词 | 朗读 |
| 下 | 下一个词 | 朗读 |
| 菜单 | 朗读 | **深睡**（只能按上/菜单唤醒；按住下上电会进下载模式） |

- 60 秒不动自动深睡；进度存 NVS，唤醒回到原词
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

- libopus **1.1.2 定点**（`lib/opus/`，从 npm `node-opus` 的 `deps/opus` 取，配置在 `lib/opus/include/config.h`），解 16 kHz 单声道
- 定时器 16 kHz 中断把 PCM 按 8 位占空比写 SDM，载波 **8 MHz**（prescale 10）
- 音量 **−12 dB**（`s_shift = 10`）：实测定案，1 MHz 或满音量都有明显“滋滋”
- 播完立刻把 GPIO21 拉低、功放 CTRL 拉低，空闲不嗡

## 已知限制

- loopTask 栈必须是 32 KB（`-DARDUINO_LOOP_STACK_SIZE=32768`），opus 解码一帧就要十几 KB，默认 8 KB 会栈溢出
- 固件**不开 USB 串口**（`ARDUINO_USB_CDC_ON_BOOT=0`）：Arduino 的 HWCDC SOF tick 钩子在 flash 写入时会崩，正式版不需要串口日志；调试版加 `-DWC_DEBUG` 并**避开 NVS 写**
- 释义最多显示 3 行，超出的截断
- 只支持一本书（CET4）、一种音色（af_heart）
