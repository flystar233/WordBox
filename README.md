# 单词机（word-card）

卡片大小的便携背单词机，配备 2.13 寸黑白全反射屏、三颗侧按键和离线 Opus 读音。设备基于 ESP32-C3 与 16 MiB 外挂 Flash，内置 16 本英日词书、全量双语详解、学习进度持久化和可调自动深睡。

![三按键版单词机外观](docs/enclosure/3key/front.png)

## 主要规格

| 项目 | 参数 |
|---|---|
| 屏幕 | 2.13 寸全反射 TFT（ST7305，250 × 122，4 线 SPI），静止 600 ms 自动切 LPM 低频保持 |
| 主控与存储 | ESP32-C3 + 16 MiB 外挂 Flash（W25Q128JVSIQ） |
| 词库与详解 | 16 本词书（英语 10 本、日语 JLPT N5～N1 共 5 本、常用短语 1 本），去重 25,912 词，全量压缩详解 |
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
| 上键 | 撤销上一次跳过或评分 | 记得 | 上一页 | 上移选中项 | 打开词书列表 |
| 下键 | 已熟跳过 | 忘了（回队尾重练） | 下一页 | 下移选中项 | 重听当前词读音 |
| 中键 | 揭晓释义 | 查看详解 | 返回词卡 | 确定当前项 | 进入或退出设置 |

其他行为说明：

- **复习机制**：每轮优先排入待重练和上轮错词的巩固词，再补最多 5 个新词。本轮答完自动开启下一轮，不中断刷词。本轮点过“忘了”的词重练答对后会进入下轮巩固，下一轮首次答对才记为掌握。
- **读音与静音**：单词读音默认关闭，需在设置页手动开启；开机、唤醒和复位保持安静。在设置页切音量时，读音开启会播当前词试听，关闭时保持静音。
- **自动深睡**：连续无操作达到设定时长（1 / 5 / 10 / 30 分钟或关闭，默认 10 分钟）后自动断屏并锁存电源引脚进入深睡，按上键或中键唤醒。时长在设置页切换并保存在 NVS。
- **按键抗干扰**：消抖 30 ms，完整按下短于 50 ms 的脉冲直接丢弃，避免设备静置时因引脚毛刺自行跳词或朗读。

## 续航估算

按 300 mAh 电池估算。翻词按每次约 0.15 s / 22 mA、发音按每次约 0.9 s / 115 mA 计入。

| 使用强度 | 每天耗电 | 续航 |
|---|---:|---:|
| 轻：累计亮屏 1 h、翻词 200 次、发音 100 次 | 约 13 mAh | 约 23 天 |
| 中：累计亮屏 2 h、翻词 500 次、发音 200 次 | 约 26 mAh | 约 11 天 |
| 重：累计亮屏 4 h、翻词 800 次、发音 300 次 | 约 49 mAh | 约 6 天 |
| 纯深睡 | 0.022 mA | 数百天（实际受电池自放电限制） |

要点：

- **亮屏期间主控才是主要负载**。LPM 只把屏幕降到约 14 µA，ESP32-C3 主循环仍全速运行（空闲约 10～20 mA），因此常亮时整机约 10～20 mA，仅能撑 15～30 小时。上表按 10 mA 计算，若实测接近 20 mA，续航大致减半。
- **深睡是唯一真正省电的状态**（22 µA）。设置页选择“关闭深睡”后设备不会自动入睡，续航会从“天”级降到“十几小时”级，只在需要长时间停留同一画面时使用。

## Wi-Fi 按需下载读音

读音包可放在对象存储按需下载。出厂已内置牛津 3000 和 N5 的读音；再下载别的词书时优先追加到分区末尾，原有读音保持可用，只有空间确实不够时才清空重写。

1. **配网**：长按中键进设置页，下移到 Wi-Fi 行后**短按中键**开启热点 `WordCard-Setup`。手机连上后打开 `192.168.4.1`，选择或填写 2.4 GHz Wi-Fi 与密码，读音包地址**留空即用固件内置默认地址**。凭证保存在 NVS，后续无需重复配置。
2. **下载**：长按上键进词书列表，选一本没有读音的词书按中键，弹出提示页后按中键开始下载。屏幕显示进度条，全部写完后才原子写入目录头，中断不会破坏已有读音。下载过程按中键可取消。
3. **实现要点**：联网前校验电压不低于 3.55 V；下载前临时释放 Opus 解码器与 PCM 缓冲给 Wi-Fi/TLS 使用，结束后立刻恢复并关闭 Wi-Fi。关闭 Modem Sleep、预擦 64 KiB 块、16 KiB 流式缓冲，1 MB 包约 3 s 完成。
4. **文件名匹配**：英语依次尝试 `<tag>_ava_celt20.bin`、`<tag>_ava_celt14.bin`、`<tag>.bin`；日语依次尝试 `<tag>_nanami_celt20.bin`、`<tag>.bin`。因此直接把 `data/audio/pack/` 下的产物上传即可，无需改名。
5. **默认地址**：编译时从本地 `firmware/mvp/.pio/local/net_defaults.h` 读取（已被 `.gitignore` 排除），不写入公开仓库。

## 16 MiB Flash 分区

| 分区 | 偏移 | 大小 | 内容 |
|---|---|---|---|
| `app0` | `0x010000` | 3 MiB | 固件与内嵌点阵字库（含 Wi-Fi 与 TLS） |
| `dict` | `0x310000` | 2 MiB | 全部 25,912 词全局词典 |
| `books` | `0x510000` | 256 KiB | 16 本词书目录与词号表 |
| `audio` | `0x550000` | 6.5 MiB | 读音包目录与包体（出厂牛津 3000 + N5，可联网追加，最多 24 本） |
| `examples` | `0xBD0000` | 3.875 MiB | 全量 16 本书 WCEX v2 压缩详解 |
| `progress` | `0xFB0000` | 128 KiB | 启动与按键诊断日志 |
| `coredump` | `0xFD0000` | 64 KiB | 异常崩溃转储 |
| `study` | `0xFE0000` | 128 KiB | 双银行持久化学习记录（`WCS2`） |

## 编译与烧录

词库源 JSON、音频文件和生成的点阵字库不纳入 Git 跟踪。英语词库放在 `data/books/`，日语词库由 OK JLPT 五级 JSON 生成到 `data/books_ja/`，词组词典由 `data/src/phrase/phrase.mdx` 生成到 `data/books_phrase/`，之后按以下顺序生成数据镜像并烧录：

```powershell
# 1. 生成词库、详解与点阵字库（输出到 firmware/mvp/.pio/local/）
node tools/okjlpt_book.js
node tools/phrasebook.js
node tools/dictpack.js
node tools/examplepack.js
python tools/fontpack.py --mvp --chars firmware/mvp/.pio/local/dict.chars.txt

# 2. 合成与打包读音（默认：牛津 3000 + 日语 N5，20 kbps lowdelay CELT）
#    英语 Ava -10%，日语由 tools/okjlpt_nanami.py 用 Nanami 以 -20% 语速生成
python tools/tts_edge.py --book ox3000 --lang en --voice en-US-AvaNeural --output-dir data/audio/ava_celt20
python tools/okjlpt_nanami.py --rate -20%
node tools/audiopack.js ox3000 ava_celt20 --check
node tools/audiopack.js n5 nanami_celt20 --check
node tools/audiodir.js ox3000_ava n5_nanami_celt20

# 3. 编译并整机烧录（深睡时先按上键或中键唤醒）
cd firmware/mvp
pio run -e mvp
.\flash.ps1 -Port COM8 -Baud 921600
```

## 硬件、外壳与数据说明

- 原理图、PCB 叠层、功耗、GPIO、3D 打印外壳参数与完整 BOM 见 [docs/hardware.md](docs/hardware.md)。
- 固件架构、读音编码细节与诊断日志解析见 [firmware/mvp/README.md](firmware/mvp/README.md)。
- 词库中的柯林斯英文释义、OK JLPT 日语释义与例句以及微软 Edge TTS 合成读音均仅限个人自用；如需公开发布，请换用 MIT 协议的 ECDICT / 公开 JLPT 词表与 Kokoro 本地语音（`tools/tts.py`）。
