# 烧 MVP 固件 + 全部词书 + 读音区 + 例句
#   flash.cmd -Port COM10
# 数据文件由 tools 生成（进 .pio/local，不进 git）：
#   node tools/dictpack.js          → dict.bin + books.bin
#   node tools/audiodir.js          → audio.bin（默认 牛津3000 + N2）
#   node tools/examplepack.js       → cet4.examples.bin
#   python tools/fontpack.py --examples ...（本机没有 Inter/Fusion 时用兜底脚本）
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
  '0x210000', "$local\dict.bin",
  '0x410000', "$local\books.bin",
  '0x450000', "$local\audio.bin",
  '0xC50000', "$local\cet4.examples.bin"
)
for ($i = 1; $i -lt $images.Count; $i += 2) {
    if (-not (Test-Path $images[$i] -PathType Leaf)) { throw "缺文件: $($images[$i])" }
}

& $py $esp --port $Port --baud $Baud --before usb_reset --after no_reset write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB @images
if ($LASTEXITCODE -ne 0) { throw '烧录失败' }

# 烧完真复位一次：USB-JTAG 的软复位不会重新采样 strapping，不加这句会停在下载模式
& $py $esp --port $Port --baud $Baud --before usb_reset --after hard_reset flash_id | Out-Null
Write-Host '烧完，已复位。'