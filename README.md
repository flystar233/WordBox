# 词匣 WordBox

卡片大小的便携背单词机，配备 2.13 寸黑白全反射屏、三颗侧按键和离线 Opus 读音。设备采用 ESP32-C3 和 16 MiB 外挂 Flash，内置 16 本词书，支持间隔复习、学习进度保存和可调自动深睡。

![三按键版单词机外观](docs/enclosure/3key/front.png)

[项目介绍（HTML）](docs/open-source-description.html) · [360° 外观](docs/enclosure/3key/turntable.gif) · [外壳与亚克力爆炸图](docs/enclosure/3key/acrylic-exploded.gif)

## 主要规格

| 项目 | 参数 |
|---|---|
| 屏幕 | 2.13 寸全反射 TFT（ST7305，250 × 122，4 线 SPI），静止 600 ms 自动切 LPM 低频保持 |
| 主控与存储 | ESP32-C3 + 16 MiB 外挂 Flash（W25Q128JVSIQ） |
| 词库与详解 | 16 本词书（英语 10 本、日语 JLPT N5～N1 共 5 本、常用短语 1 本），共 23,922 个全局词条，提供释义及词库收录的详解和例句 |
| 读音 | 16 kHz Opus（20 kbps lowdelay CELT，40 ms 包），8 倍线性插值和一阶噪声整形，SDM 输出 |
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
| 下键 | 已熟跳过 | 忘了（本轮最多重练一次） | 下一页 | 下移选中项 | 重听当前词读音 |
| 中键 | 揭晓释义 | 查看详解 | 返回词卡 | 确定当前项 | 进入或退出设置 |

- **复习机制**采用 Leitner 间隔复习。每轮最多 10 词，优先选择到期词，再补最多 5 个新词。达到 7 天档的词计入已掌握。设置页可调整每日新词上限和复习强度，默认每天 20 个新词、标准强度。具体规则见 [固件说明](firmware/mvp/README.md#学习模式与存储)。
- **今日完成**按当前词书判断。没有到期词和额度内的新词时，设备会停在完成页。有可提前复习的词时，按中键可开始一轮额外练习。
- **跳过基础词**默认关闭。开启后，英语单词书会跳过 `a`、`under`、`apple` 等基础词的新学和复习。关闭后按原有学习进度排词。
- **读音**默认关闭，可在设置页开启。读音开启时，调整音量会播放当前词试听。
- **自动深睡**默认为空闲 10 分钟后触发，可在设置页改为 1、5、30 分钟或关闭。进入深睡前设备会关闭屏幕，按上键或中键唤醒。时长保存在 NVS。
- **按键**消抖时间为 30 ms，固件会忽略短于 50 ms 的按下脉冲。

## 续航估算

按 300 mAh 电池估算。翻词按每次约 0.15 s / 22 mA、发音按每次约 0.9 s / 115 mA 计入。

| 使用强度 | 每天耗电 | 续航 |
|---|---:|---:|
| 轻：累计亮屏 1 h、翻词 200 次、发音 100 次 | 约 13 mAh | 约 23 天 |
| 中：累计亮屏 2 h、翻词 500 次、发音 200 次 | 约 26 mAh | 约 11 天 |
| 重：累计亮屏 4 h、翻词 800 次、发音 300 次 | 约 49 mAh | 约 6 天 |
| 纯深睡 | 0.022 mA | 数百天（实际受电池自放电限制） |

屏幕静止时进入低功耗模式（LPM），屏幕电流约 14 µA。亮屏时的主要负载是仍在运行的 ESP32-C3，整机电流约 10 mA～20 mA。上表按 10 mA 估算亮屏待机。若关闭自动深睡并持续亮屏，估算续航约 15 小时～30 小时。

## Wi-Fi 按需下载读音

默认烧录的读音镜像包含牛津 3000 和 N5。其他词书的读音包可放在对象存储上，按需下载。

1. 长按中键进入设置页，选中 Wi-Fi 后短按中键开启热点 `WordCard-Setup`。手机连上后，打开 `http://192.168.4.1`，填写 2.4 GHz Wi-Fi 凭证和读音包所在目录的地址。编译时若在 `firmware/mvp/.pio/local/net_defaults.h` 中配置了 `WC_DEFAULT_AUDIO_URL`，地址可留空。凭证保存在 NVS。
2. 长按上键打开词书列表，选中缺少读音的词书。按中键进入提示页，再按一次中键下载。下载时按中键可取消。配网和下载都要求电池电压至少为 3.55 V。下载完成后可直接播放读音。
3. 追加新包时，固件先写包体，再擦写读音目录。若分区末尾空间不足，固件会先清空旧目录再写新包。清空后下载中断，旧读音将不可用。更新目录扇区时断电也可能使目录失效。
4. 英语读音包依次匹配 `<tag>_ava_celt20.bin`、`<tag>_ava_celt14.bin` 和 `<tag>.bin`。日语依次匹配 `<tag>_nanami_celt20.bin` 和 `<tag>.bin`。其中 `<tag>` 是词书标识，例如 `ox3000` 或 `n5`。

当前 `audiodir.js` 生成的烧录镜像把首个读音包紧接目录存放。首次联网下载并擦写目录时，落在同一扇区的首包会失效，之后可按需重新下载对应读音。

## 16 MiB Flash 分区

| 分区 | 偏移 | 大小 | 内容 |
|---|---|---|---|
| `app0` | `0x010000` | 3 MiB | 固件与内嵌点阵字库（含 Wi-Fi 与 TLS） |
| `dict` | `0x310000` | 2 MiB | 23,922 个全局词条 |
| `books` | `0x510000` | 256 KiB | 16 本词书目录与词号表 |
| `audio` | `0x550000` | 6.5 MiB | 读音包目录与包体（出厂牛津 3000 + N5，可联网追加，最多 24 本） |
| `examples` | `0xBD0000` | 3.875 MiB | 16 本词书共用的 WCEX v2 压缩详解 |
| `progress` | `0xFB0000` | 128 KiB | 启动与按键诊断日志 |
| `coredump` | `0xFD0000` | 64 KiB | 异常崩溃转储 |
| `study` | `0xFE0000` | 128 KiB | 双银行持久化学习记录（`WCS3`） |

## 编译与烧录

从仓库根目录运行下列命令。词库打包直接读取 `data/books/`、`data/books_ja/` 和 `data/books_phrase/` 中已提交的 JSON。完整构建还需要 Node.js、Python（Pillow、`edge-tts`、NumPy、SoundFile 和 SciPy）、带 `libopus` 的 FFmpeg、PlatformIO 和本地字体。字体路径见 [固件说明](firmware/mvp/README.md#编译和烧录)。已有与当前词书匹配的 `audio.bin` 时可跳过读音生成步骤。

```powershell
# 1. 生成词库、详解与点阵字库（输出到 firmware/mvp/.pio/local/）
node tools/dictpack.js
node tools/examplepack.js
python tools/fontpack.py --mvp --chars firmware/mvp/.pio/local/dict.chars.txt

# 2. 合成与打包牛津 3000 和 N5 的读音
python tools/tts_edge.py --book ox3000 --lang en --voice en-US-AvaNeural --rate=-10% --output-dir data/audio/ava_celt20
python tools/tts_edge.py --book n5 --lang ja --voice ja-JP-NanamiNeural --rate=-20% --output-dir data/audio/nanami_celt20
node tools/audiopack.js ox3000 ava_celt20
node tools/audiopack.js n5 nanami_celt20
node tools/audiodir.js ox3000_ava_celt20 n5_nanami_celt20

# 3. 编译并整机烧录（将 COM8 换成设备端口，深睡时先按上键或中键唤醒）
cd firmware/mvp
pio run -e mvp
.\flash.ps1 -Port COM8 -Baud 921600
```

## 学习统计网页

下载 [词匣学习统计 HTML](site/wordbox/stats/wordbox-stats.html)，用桌面版 Chrome 或 Edge 打开。只需这一个文件，可以离线使用，无需安装 Python、Node.js 或 PlatformIO，也无需启动本地服务。

1. 通过 USB 数据线连接词匣，并唤醒设备。
2. 点击“从设备读取”，在浏览器弹出的对话框里选中词匣的串口，然后点击“连接”。
3. 等待读取完成。设备会短暂重启，网页读取学习记录、词书目录和有学习记录的词条。

网页支持按词书查看掌握进度、未来 7 天的复习安排和词条明细。数据保存在本机浏览器，每次同步会给学习趋势增加一个观测点。也可以通过“导入”加载已有备份。

要记录真实学习日期，在设备的设置中打开“校准时间”。用手机连接 `WordCard-Setup`，访问 `http://192.168.4.1` 并点“使用手机时间”。之后的评分会带上日期和时间。同步后，点击某个词的学习次数查看明细。

## 硬件、外壳与数据说明

- 原理图、PCB 叠层、功耗、GPIO、3D 打印外壳参数与完整 BOM 见 [docs/hardware.md](docs/hardware.md)。
- 固件架构、读音编码细节与诊断日志解析见 [firmware/mvp/README.md](firmware/mvp/README.md)。
- 词库包含柯林斯英文释义、OK JLPT 日语释义与例句，示例命令使用微软 Edge TTS 生成读音。公开发布词库或读音包前，请逐项核对来源的再分发许可。
