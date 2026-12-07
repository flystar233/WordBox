# 烧 MVP 固件 + 全部词书 + 读音区 + 例句
#   flash.cmd -Port COM10
# 数据文件由 tools 生成（进 .pio/local，不进 git）：
#   node tools/phrasebook.js        → data/books_phrase（词组书，dictpack 的输入）
#   node tools/dictpack.js          → dict.bin + books.bin
#   node tools/audiodir.js          → audio.bin（默认 牛津3000 + N5）
#   node tools/examplepack.js       → examples.bin
#   python tools/fontpack.py --mvp --chars firmware/mvp/.pio/local/dict.chars.txt
# 深睡时 USB 断电，先按一下板上的键唤醒再烧。
param([string]$Port = 'COM10', [int]$Baud = 460800)

$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path "$here\..\..").Path
$py = Join-Path $env:USERPROFILE '.platformio\penv\Scripts\python.exe'
$esp = Join-Path $env:USERPROFILE '.platformio\packages\tool-esptoolpy\esptool.py'
$build = Join-Path $here '.pio\build\mvp'
$local = Join-Path $here '.pio\local'

$images = @(
  '0x0',      "$build\bootloader.bin",
  '0x8000',   "$build\partitions.bin",
  '0x10000',  "$build\firmware.bin",
  '0x310000', "$local\dict.bin",
  '0x510000', "$local\books.bin",
  '0x550000', "$local\audio.bin",
  '0xBD0000', "$local\examples.bin"
)
for ($i = 1; $i -lt $images.Count; $i += 2) {
    if (-not (Test-Path $images[$i] -PathType Leaf)) { throw "缺文件: $($images[$i])" }
}
if ((Get-Item -LiteralPath "$local\dict.bin").Length -gt 0x200000) { throw 'dict.bin exceeds the 2 MiB partition' }
if ((Get-Item -LiteralPath "$local\books.bin").Length -gt 0x040000) { throw 'books.bin exceeds the 256 KiB partition' }
if ((Get-Item -LiteralPath "$local\audio.bin").Length -gt 0x680000) { throw 'audio.bin exceeds the 6.5 MiB partition' }
if ((Get-Item -LiteralPath "$local\examples.bin").Length -gt 0x3E0000) { throw 'examples.bin exceeds the 3.875 MiB partition' }

& $py $esp --port $Port --baud $Baud --before usb_reset --after no_reset write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB @images
if ($LASTEXITCODE -ne 0) { throw '烧录失败' }

# 烧完真复位一次：USB-JTAG 的软复位不会重新采样 strapping，不加这句会停在下载模式
& $py $esp --port $Port --baud $Baud --before usb_reset --after hard_reset flash_id | Out-Null
Write-Host '烧完，已复位。'