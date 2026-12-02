# 烧 MVP 固件 + 词库 + 读音包
#   flash.cmd -Port COM10
# 深睡时 USB 断电，先按一下板上的键唤醒再烧。
param([string]$Port = 'COM10', [int]$Baud = 460800)

$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path "$here\..\..").Path
$py = Join-Path $env:USERPROFILE '.platformio\penv\Scripts\python.exe'
$esp = Join-Path $env:USERPROFILE '.platformio\packages\tool-esptoolpy\esptool.py'
$build = Join-Path $here '.pio\build\mvp'
$words = Join-Path $root 'data\db\cet4.bin'
$audio = Join-Path $root 'data\audio\pack\cet4_af_heart.bin'

$images = @('0x0', "$build\bootloader.bin", '0x8000', "$build\partitions.bin", '0x10000', "$build\firmware.bin", '0x210000', $words, '0x290000', $audio)
$images += @('0x6A0000', (Join-Path $here '.pio\local\cet4.examples.bin'))
for ($i = 1; $i -lt $images.Count; $i += 2) {
    if (-not (Test-Path $images[$i] -PathType Leaf)) { throw "缺文件: $($images[$i])" }
}

& $py $esp --port $Port --baud $Baud --before usb_reset --after no_reset write_flash --flash_mode dio --flash_freq 80m --flash_size 16MB @images
if ($LASTEXITCODE -ne 0) { throw '烧录失败' }

# 烧完真复位一次：USB-JTAG 的软复位不会重新采样 strapping，不加这句会停在下载模式
& $py $esp --port $Port --baud $Baud --before usb_reset --after hard_reset flash_id | Out-Null
Write-Host '烧完，已复位。'