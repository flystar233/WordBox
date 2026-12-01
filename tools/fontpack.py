#!/usr/bin/env python3
"""把词库用到的字符栅格化成设备用点阵字库（1bpp），输出 C 头文件。

  python tools/fontpack.py                      # 读 data/db/cet4.chars.txt
  python tools/fontpack.py --chars data/db/cet4.chars.txt

输出：firmware/mvp/src/font12.h（12px，拉丁 + 汉字）、font20.h（20px，仅 ASCII）
字形结构（每个 7 字节，排序后二分查）：
  u16 cp; u8 w, h; i8 xoff, yoff; u16 off;  puis 位图（每行按字节对齐，1=黑）
"""
import argparse
import os
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'firmware', 'mvp', 'src')

FONT_CJK = r'C:\Windows\Fonts\msyh.ttc'      # 微软雅黑（常规）
FONT_LAT = r'C:\Windows\Fonts\msyhbd.ttc'    # 微软雅黑 粗（英文单词用）
FONT_LATIN_IPA = r'C:\Windows\Fonts\segoeui.ttf'   # Segoe UI，IPA 覆盖好


def glyph(font, ch):
    bbox = font.getbbox(ch, anchor='ls')
    if bbox[2] <= bbox[0] or bbox[3] <= bbox[1]:
        return None
    x0, y0, x1, y1 = bbox
    w, h = x1 - x0, y1 - y0
    img = Image.new('1', (w, h), 0)
    ImageDraw.Draw(img).text((-x0, -y0), ch, font=font, fill=1, anchor='ls')
    adv = int(round(font.getlength(ch)))
    return dict(cp=ord(ch), w=w, h=h, xoff=x0, yoff=y0, adv=adv, bits=img.tobytes())


def emit(name, glyphs, size, note):
    glyphs.sort(key=lambda g: g['cp'])
    blob = b''
    table = []
    for g in glyphs:
        table.append((g['cp'], g['w'], g['h'], g['xoff'], g['yoff'], len(blob)))
        blob += g['bits']
    path = os.path.join(OUT, name)
    with open(path, 'w', encoding='utf-8') as f:
        f.write(f'// {note}：{len(glyphs)} 字形，{size}px，1bpp\n')
        f.write('#pragma once\n#include <stdint.h>\n\n')
        f.write('#ifndef WC_GLYPH_DEF\n#define WC_GLYPH_DEF\ntypedef struct { uint16_t cp; uint8_t w, h; int8_t xoff, yoff; uint16_t off; } Glyph;\n#endif\n')
        f.write(f'static const uint8_t {name[:-2]}_bits[] = {{\n')
        for i in range(0, len(blob), 16):
            f.write('  ' + ','.join(str(b) for b in blob[i:i + 16]) + ',\n')
        f.write('};\n')
        f.write(f'static const Glyph {name[:-2]}_glyphs[] = {{\n')
        for (cp, w, h, xo, yo, off) in table:
            f.write(f'  {{0x{cp:04X}, {w}, {h}, {xo}, {yo}, {off}}},\n')
        f.write('};\n')
        f.write(f'static const int {name[:-2]}_count = {len(glyphs)};\n')
        f.write(f'static const int {name[:-2]}_size = {size};\n')
    print(f'{name}: {len(glyphs)} 字形, 位图 {len(blob) / 1024:.1f} KB')


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--chars', default=os.path.join(ROOT, 'data', 'db', 'cet4.chars.txt'))
    a = ap.parse_args()
    chars = set(chr(c) for c in range(0x20, 0x7F))
    if os.path.exists(a.chars):
        chars |= set(open(a.chars, encoding='utf-8').read())
    chars.discard('\x00')
    # 去掉控制字符和渲染不了的
    chars = {c for c in chars if ord(c) >= 0x20 and c not in '\r\n\t'}
    os.makedirs(OUT, exist_ok=True)

    f12 = ImageFont.truetype(FONT_CJK, 12)
    g12 = [g for g in (glyph(f12, c) for c in sorted(chars)) if g]
    emit('font12.h', g12, 12, '正文（音标、中文释义）')

    # 音标单独一套：segoe 的 IPA 覆盖比雅黑好
    f12l = ImageFont.truetype(FONT_LATIN_IPA, 12)
    ipa = [chr(c) for c in range(0x20, 0x7F)] + [chr(c) for c in range(0x250, 0x300)]
    g12l = [g for g in (glyph(f12l, c) for c in ipa) if g]
    emit('font12l.h', g12l, 12, '音标（IPA）')

    f20 = ImageFont.truetype(FONT_LAT, 20)
    ascii_chars = [chr(c) for c in range(0x20, 0x7F)]
    g20 = [g for g in (glyph(f20, c) for c in ascii_chars) if g]
    emit('font20.h', g20, 20, '英文单词')


if __name__ == '__main__':
    sys.exit(main())
