# 单词机（word-card）

卡片大小的便携背单词机，配备 2.13 寸黑白全反射屏、三颗侧按键和离线 Opus 读音。设备基于 ESP32-C3 与 16 MiB 外挂 Flash，内置 15 本英日词书、全量双语详解、学习进度持久化和 10 分钟自动深睡。

![三按键版单词机外观](docs/enclosure/3key/overview.png)

## 主要规格

| 项目 | 参数 |
|---|---|
| 屏幕 | 2.13 寸全反射 TFT（ST7305，250 × 122，4 线 SPI），静止 600 ms 自动切 LPM 低频保持 |
| 主控与存储 | ESP32-C3 + 16 MiB 外挂 Flash（W25Q128JVSIQ） |
| 词库与详解 | 15 本词书（英语 10 本、日语 JLPT N5～N1 共 5 本），去重 22,518 词，全量压缩详解 |
| 读音 | 16 kHz Opus（20 kbps lowdelay CELT，40 ms 包），4× 线性插值 + 二阶噪声整形 SDM 输出 |
| 操作与电源 | 3 颗侧按键（上、中键、下），402530 锂电池（300 mAh），USB-C 充电 |
| 整机尺寸 | 64.9 × 30.87 × 13.21 mm，PETG 3D 打印外壳 + 1 mm 亚克力面板 |

## 仓库目录

| 路径 | 说明 |
|---|---|
| `firmware/mvp/` | ESP32-C3 正式固件源码、16 MiB 分区表和一键烧录脚本 |
| `tools/` | 词库、详解、字库、读音合成与打包工具，以及外壳和原理图生成脚本 |
| `cad/enclosure-3key/` | 三键版外壳 STEP/STL 文件（`plate.stl` 可整盘打印） |
| `cad/acrylic/` | 嘉立创亚克力面板下单 DXF 图纸 |
| `docs/hardware.md` | 原理图、功耗、GPIO、PCB 布局、外壳结构和完整 BOM |
| `firmware/mvp/README.md` | 固件操作说明、分区表、编译步骤和启动诊断日志格式 |

## 按键与学习交互

固件只保留学习模式。首次开机检测到无学习记录时，会提示选择词书；之后开机或唤醒直接回到当前学习卡。长按按满 500 ms 立即触发，播音期间按下任意键会立刻打断语音并响应操作。

| 按键 | 未揭晓词卡（短按） | 已揭晓词卡（短按） | 详解页（短按） | 设置页（短按） | 长按（500 ms） |
|---|---|---|---|---|---|
| 上键 | 撤销上一次跳过或评分 | 记得 | 上一页 | 开关单词读音 | 打开词书列表 |
| 下键 | 已熟跳过 | 忘了（回队尾重练） | 下一页 | 切换音量（0 dB～-18 dB） | 重听当前词读音 |
| 中键 | 揭晓释义 | 查看详解 | 返回词卡 | 返回词卡 | 进入或退出设置 |

其他行为说明：

- **复习机制**：每轮优先排入待重练和上轮错词的巩固词，再补最多 5 个新词。本轮答完自动开启下一轮，不中断刷词。本轮点过“忘了”的词重练答对后会进入下轮巩固，下一轮首次答对才记为掌握。
- **读音与静音**：单词读音默认关闭，需在设置页手动开启；开机、唤醒和复位保持安静。在设置页切音量时，读音开启会播当前词试听，关闭时保持静音。
- **自动深睡**：连续 10 分钟无按键操作后自动断屏并锁存电源引脚进入深睡，按上键或中键唤醒。

## 16 MiB Flash 分区

| 分区 | 偏移 | 大小 | 内容 |
|---|---|---|---|
| `app0` | `0x010000` | 2 MiB | 固件与内嵌点阵字库 |
| `dict` | `0x210000` | 1.5 MiB | 全部 22,518 词全局词典 |
| `books` | `0x390000` | 256 KiB | 15 本词书目录与词号表 |
| `audio` | `0x3D0000` | 8.75 MiB | 读音包目录（默认装牛津 3000 + N5，占 5.49 MiB） |
| `examples` | `0xC90000` | 3.125 MiB | 全量 15 本书 WCEX v2 压缩详解 |
| `progress` | `0xFB0000` | 128 KiB | 启动与按键诊断日志 |
| `coredump` | `0xFD0000` | 64 KiB | 异常崩溃转储 |
| `study` | `0xFE0000` | 128 KiB | 双银行持久化学习记录（`WCS2`） |

## 编译与烧录

词库源 JSON、音频文件和生成的点阵字库不纳入 Git 跟踪。在仓库根目录准备好 `data/books/` 与 `data/books_ja/` 后，按以下顺序生成数据镜像并烧录：

```powershell
# 1. 生成词库、详解与点阵字库（输出到 firmware/mvp/.pio/local/）
node tools/dictpack.js
node tools/examplepack.js
python tools/fontpack.py --mvp --chars firmware/mvp/.pio/local/dict.chars.txt

# 2. 合成与打包读音（默认：牛津 3000 + 日语 N5，20 kbps lowdelay CELT，-10% 语速）
python tools/tts_edge.py --book ox3000 --lang en --voice en-US-AvaNeural --output-dir data/audio/ava_celt20
python tools/tts_edge.py --book n5 --lang ja --voice ja-JP-NanamiNeural --output-dir data/audio/nanami_celt20
node tools/audiopack.js ox3000 ava_celt20 --check
node tools/audiopack.js n5 nanami_celt20 --check
node tools/audiodir.js

# 3. 编译并整机烧录（深睡时先按上键或中键唤醒）
cd firmware/mvp
pio run -e mvp
.\flash.ps1 -Port COM8 -Baud 921600
```

## 硬件、外壳与数据说明

- 原理图、PCB 叠层、功耗、GPIO、3D 打印外壳参数与完整 BOM 见 [docs/hardware.md](docs/hardware.md)。
- 固件架构、读音编码细节与诊断日志解析见 [firmware/mvp/README.md](firmware/mvp/README.md)。
- 词库中的柯林斯英文释义、小学馆日语释义以及微软 Edge TTS 合成读音均仅限个人自用；如需公开发布，请换用 MIT 协议的 ECDICT / JLPT 词表与 Kokoro 本地语音（`tools/tts.py`）。
