#!/usr/bin/env python3
"""按固件里的同一套字库和版式，把单词页渲染成 PNG（3 倍放大）核对版式。

  python tools/preview_ui.py            # 第 1 个词
  python tools/preview_ui.py 100        # 第 100 个词
输出 docs/screens/mvp-preview.png
"""
import os
import re
import struct
import sys

from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
VIEW_W, VIEW_H = 250, 122


def parse_font(path):
    src = open(path, encoding='utf-8').read()
    m = re.search(r'_bits\[\] = \{(.*?)\};', src, re.S)
    bits = bytes(int(x) for x in m.group(1).replace('\n', ' ').split(',') if x.strip())
    body = re.search(r'_glyphs\[\] = \{(.*?)\};', src, re.S).group(1)
    glyphs = []
    for m in re.finditer(r'\{0x([0-9A-F]+),\s*(\d+),\s*(\d+),\s*(-?\d+),\s*(-?\d+),\s*(\d+)\}', body):
        cp, w, h, xo, yo, off = m.groups()
        glyphs.append(dict(cp=int(cp, 16), w=int(w), h=int(h), xoff=int(xo), yoff=int(yo), off=int(off)))
    glyphs.sort(key=lambda g: g['cp'])
    return bits, glyphs


def db_load(idx):
    raw = open(os.path.join(ROOT, 'data', 'db', 'cet4.bin'), 'rb').read()
    n = struct.unpack('<I', raw[8:12])[0]
    data0 = 20 + 4 * (n + 1)
    off = struct.unpack('<II', raw[20 + 4 * idx:28 + 4 * idx])
    p = data0 + off[0]
    wl = raw[p]; w = raw[p + 1:p + 1 + wl].decode('utf-8', 'replace'); p += 1 + wl
    pl = raw[p]; ph = raw[p + 1:p + 1 + pl].decode('utf-8', 'replace'); p += 1 + pl
    cl = raw[p]; cn = raw[p + 1:p + 1 + cl].decode('utf-8', 'replace')
    return n, w, ph, cn


class Canvas:
    def __init__(self):
        self.img = Image.new('L', (VIEW_W, VIEW_H), 255)

    def put(self, x, y, black=True):
        if 0 <= x < VIEW_W and 0 <= y < VIEW_H:
            self.img.putpixel((x, y), 0 if black else 255)

    def text(self, x, ybase, s, bits, glyphs):
        for ch in s:
            cp = ord(ch)
            g = next((q for q in glyphs if q['cp'] == cp), None)
            if not g:
                x += 6
                continue
            stride = (g['w'] + 7) // 8
            for row in range(g['h']):
                for col in range(g['w']):
                    if bits[g['off'] + row * stride + (col >> 3)] & (0x80 >> (col & 7)):
                        self.put(x + g['xoff'] + col, ybase + g['yoff'] + row)
            x += g['w'] + 1

    def width(self, s, glyphs):
        w = 0
        for ch in s:
            g = next((q for q in glyphs if q['cp'] == ord(ch)), None)
            w += (g['w'] + 1) if g else 6
        return w


def main():
    idx = int(sys.argv[1]) if len(sys.argv) > 1 else 0
    b12, g12 = parse_font(os.path.join(ROOT, 'firmware', 'mvp', 'src', 'font12.h'))
    b12l, g12l = parse_font(os.path.join(ROOT, 'firmware', 'mvp', 'src', 'font12l.h'))
    b20, g20 = parse_font(os.path.join(ROOT, 'firmware', 'mvp', 'src', 'font20.h'))
    n, w, ph, cn = db_load(idx)

    c = Canvas()
    c.text(6, 26, w, b20, g20)
    if ph:
        c.text(6, 42, ph, b12l, g12l)

    y, line = 62, 0
    p = 0
    while p < len(cn) and line < 3:
        start = p
        wpx = 0
        last_break = None
        while p < len(cn):
            g = next((q for q in g12 if q['cp'] == ord(cn[p])), None)
            adv = (g['w'] + 1) if g else 6
            if wpx + adv > VIEW_W - 12:
                break
            wpx += adv
            if cn[p] in ' ,;':
                last_break = p
            p += 1
        if p < len(cn) and last_break and last_break > start:
            p = last_break
        c.text(6, y, cn[start:p], b12, g12)
        y += 16
        line += 1
        while p < len(cn) and cn[p] in ' \n':
            p += 1

    foot = f'{idx + 1} / {n}'
    c.text(VIEW_W - 6 - c.width(foot, g12), VIEW_H - 4, foot, b12, g12)

    big = c.img.resize((VIEW_W * 3, VIEW_H * 3), Image.NEAREST)
    out = os.path.join(ROOT, 'docs', 'screens', 'mvp-preview.png')
    os.makedirs(os.path.dirname(out), exist_ok=True)
    big.save(out)
    print(f'{w} | {ph} | {cn[:40]} → {out}')


if __name__ == '__main__':
    sys.exit(main())
