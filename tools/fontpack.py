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
import re
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'firmware', 'mvp', 'src')

FONT_CJK = r'C:\Windows\Fonts\msyh.ttc'      # 微软雅黑（常规）
FONT_LAT = r'C:\Windows\Fonts\msyhbd.ttc'    # 微软雅黑 粗（英文单词用）
FONT_LATIN_IPA = r'C:\Windows\Fonts\segoeui.ttf'   # Segoe UI，IPA 覆盖好

# 日语主字体、中文兜底字体（都是 SIL OFL 1.1，可随固件分发）
# 注意：Zen Maru Gothic 只有日文字形，简体中文特有的字（词/书/设/单/动/读/关…）一个都没有，
# 词库 5298 个非 ASCII 字符里它只覆盖 3572 个。所以必须按字符逐个回退到中文字体，
# 不能整页/整字段切换——例句里中日文是混在一起的。
FONT_JP = os.path.join(ROOT, 'data', 'src', 'fonts', 'zen-maru-gothic', 'ZenMaruGothic-Medium.ttf')
FONT_CN = os.path.join(ROOT, 'data', 'src', 'fonts', 'resource-han-rounded-cn', 'ResourceHanRoundedCN-Normal.ttf')
FONT_JP_BOLD = os.path.join(ROOT, 'data', 'src', 'fonts', 'zen-maru-gothic', 'ZenMaruGothic-Bold.ttf')
FONT_CN_BOLD = os.path.join(ROOT, 'data', 'src', 'fonts', 'resource-han-rounded-cn', 'ResourceHanRoundedCN-Bold.ttf')
# 释义正文用的字重：14px 太小时 Bold 偏重，Medium 更耐看
FONT_JP_BODY = os.path.join(ROOT, 'data', 'src', 'fonts', 'zen-maru-gothic', 'ZenMaruGothic-Medium.ttf')
FONT_CN_BODY = os.path.join(ROOT, 'data', 'src', 'fonts', 'resource-han-rounded-cn', 'ResourceHanRoundedCN-Medium.ttf')

MVP_OUT = os.path.join(ROOT, 'firmware', 'mvp', '.pio', 'local')
UI_CHARS = '词书设置单自动读音开关音量深睡分钟无操作当前上下选择菜单确认长按返回无法打开不可用例句释义译文未安装包学习先回想词义揭晓记得忘了保存失败请重试本轮开始没有新词或浏览一已熟跳过详解中键复习撤销重听校准时间'


class FontChain:
    """按字符逐个选字体：先问主字体有没有这个字形，没有就往后找。
    Zen Maru 缺简体中文，RHR CN 全都有，所以链尾放 RHR 能保证不漏字。"""

    def __init__(self, fonts):
        self.fonts = list(fonts)

    def _pick(self, ch):
        for f in self.fonts:
            b = f.getbbox(ch, anchor='ls')
            if b is not None and b[2] > b[0] and b[3] > b[1]:
                return f
        return None

    def getbbox(self, ch, anchor='ls'):
        f = self._pick(ch)
        return f.getbbox(ch, anchor=anchor) if f else (0, 0, 0, 0)

    def getlength(self, ch):
        f = self._pick(ch) or self.fonts[-1]
        return f.getlength(ch)

    def draw(self, draw, xy, ch, fill, anchor):
        f = self._pick(ch) or self.fonts[-1]
        draw.text(xy, ch, font=f, fill=fill, anchor=anchor)


def make_body(noto, jp_path, cn_path, size):
    """正文/词头字体。指定 --noto 时用它；否则用 Zen Maru（日语）+ RHR CN（兜底）的字体链。"""
    if noto:
        return ImageFont.truetype(noto, size)
    return FontChain([ImageFont.truetype(jp_path, size), ImageFont.truetype(cn_path, size)])


def glyph(font, ch):
    bbox = font.getbbox(ch, anchor='ls')
    if bbox[2] <= bbox[0] or bbox[3] <= bbox[1]:
        return None
    x0, y0, x1, y1 = bbox
    w, h = x1 - x0, y1 - y0
    img = Image.new('1', (w, h), 0)
    drawer = ImageDraw.Draw(img)
    if isinstance(font, FontChain):
        font.draw(drawer, (-x0, -y0), ch, 1, 'ls')
    else:
        drawer.text((-x0, -y0), ch, font=font, fill=1, anchor='ls')
    adv = int(round(font.getlength(ch)))
    return dict(cp=ord(ch), w=w, h=h, xoff=x0, yoff=y0, adv=adv, bits=img.tobytes())


def emit(name, glyphs, size, note, out=OUT):
    glyphs.sort(key=lambda g: g['cp'])
    blob = b''
    table = []
    for g in glyphs:
        table.append((g['cp'], g['w'], g['h'], g['xoff'], g['yoff'], len(blob)))
        blob += g['bits']
    wide = name == 'font_examples.h'
    if len(blob) > 0xFFFFFFFF:
        raise ValueError(f'{name}: 字形位图超出 16 位偏移范围')
    path = os.path.join(out, name)
    with open(path, 'w', encoding='utf-8') as f:
        f.write(f'// {note}：{len(glyphs)} 字形，{size}px，1bpp\n')
        f.write('#pragma once\n#include <stdint.h>\n\n')
        if wide:
            f.write('struct ExampleGlyph { uint16_t cp; uint8_t w, h; int8_t xoff, yoff; uint32_t off; };\n')
        else:
            f.write('#ifndef WC_GLYPH_DEF\n#define WC_GLYPH_DEF\ntypedef struct { uint16_t cp; uint8_t w, h; int8_t xoff, yoff; uint32_t off; } Glyph;\n#endif\n')
        f.write(f'static const uint8_t {name[:-2]}_bits[] = {{\n')
        for i in range(0, len(blob), 16):
            f.write('  ' + ','.join(str(b) for b in blob[i:i + 16]) + ',\n')
        f.write('};\n')
        glyph_type = 'ExampleGlyph' if wide else 'Glyph'
        f.write(f'static const {glyph_type} {name[:-2]}_glyphs[] = {{\n')
        for (cp, w, h, xo, yo, off) in table:
            f.write(f'  {{0x{cp:04X}, {w}, {h}, {xo}, {yo}, {off}}},\n')
        f.write('};\n')
        f.write(f'static const int {name[:-2]}_count = {len(glyphs)};\n')
        f.write(f'static const int {name[:-2]}_size = {size};\n')
    print(f'{name}: {len(glyphs)} 字形, 位图 {len(blob) / 1024:.1f} KB')


def bdf_glyphs(path, chars):
    wanted = {ord(c) for c in chars}
    result = {}
    with open(path, encoding='ascii', errors='replace') as f:
        for block in f.read().split('STARTCHAR ')[1:]:
            cp = int(re.search(r'^ENCODING (-?\d+)', block, re.M)[1])
            if cp not in wanted:
                continue
            w, h, x, y = map(int, re.search(r'^BBX (\d+) (\d+) (-?\d+) (-?\d+)', block, re.M).groups())
            if not w or not h:
                continue
            bits = bytes.fromhex(re.search(r'^BITMAP\n([\s\S]*?)\nENDCHAR', block, re.M)[1])
            if len(bits) != (w + 7) // 8 * h:
                raise ValueError(f'BDF 位图长度错误：U+{cp:04X}')
            result[chr(cp)] = dict(cp=cp, w=w, h=h, xoff=x, yoff=-y-h, bits=bits)
    return result


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--chars', default=os.path.join(ROOT, 'data', 'db', 'cet4.chars.txt'))
    ap.add_argument('--mvp', '--examples', dest='mvp', action='store_true', help='生成 MVP 所需的全部本地字库')
    ap.add_argument('--inter', help='可选：Inter 可变字体 TTF，用于英文词头和预览标题')
    ap.add_argument('--fusion-bdf', help='可选：Fusion Pixel 12 px 简体中文比例宽 BDF')
    ap.add_argument('--noto', default=None, help='正文与词头的中日文字体（指定后不再用 --jp/--cn 字体链）')
    ap.add_argument('--jp', default=FONT_JP, help='日文字体（Zen Maru Gothic），只出日文字形')
    ap.add_argument('--cn', default=FONT_CN, help='中文兜底字体（Resource Han Rounded CN），必须全覆盖')
    ap.add_argument('--jp-bold', default=FONT_JP_BODY, help='释义正文字的日文字体（默认 Medium）')
    ap.add_argument('--cn-bold', default=FONT_CN_BODY, help='释义正文字的中文字体（默认 Medium）')
    ap.add_argument('--ipa-font', default=FONT_LATIN_IPA, help='音标字体，默认 Segoe UI')
    ap.add_argument('--output', default=MVP_OUT, help='MVP 字库输出目录')
    a = ap.parse_args()
    if a.mvp:
        out = a.output
        os.makedirs(out, exist_ok=True)
        chars = set(UI_CHARS)
        with open(a.chars, encoding='utf-8') as f:
            chars.update(f.read())
        example_chars = os.path.join(MVP_OUT, 'examples.chars.txt')
        if os.path.isfile(example_chars):
            with open(example_chars, encoding='utf-8') as f:
                chars.update(f.read())
        ascii_chars = {chr(c) for c in range(0x21, 0x7f)}
        chars = {c for c in chars | ascii_chars if 0x20 < ord(c) <= 0xFFFF}
        body = bdf_glyphs(a.fusion_bdf, chars) if a.fusion_bdf else {}
        fallback = make_body(a.noto, a.jp, a.cn, 12)
        for c in chars - body.keys():
            if g := glyph(fallback, c):
                body[c] = g
        emit('font_examples.h', list(body.values()), 12, '正文和界面（Zen Maru + RHR CN）', out)

        # 释义正文单独一套 14px：圆体在 12px/1bpp 下笔画会糊成一片，放大到 14px 才分开。
        # 字重用 Medium——14px 下 Bold 在墨水屏上偏黑。界面其它文字仍用上面 12px 的那套。
        big = bdf_glyphs(a.fusion_bdf, chars) if a.fusion_bdf else {}
        body_font = make_body(a.noto, a.jp_bold, a.cn_bold, 14)
        for c in chars - big.keys():
            if g := glyph(body_font, c):
                big[c] = g
        emit('font_body.h', list(big.values()), 14, '释义正文（14px Medium）', out)

        # 日文读音也使用音标行。中日文字用正文字体，拉丁字母和 IPA 用 Segoe UI。
        ipa = ImageFont.truetype(a.ipa_font, 12)
        ipa_chars = chars | {chr(c) for c in range(0x250, 0x300)}
        emit('font12l.h', [g for c in ipa_chars if (g := glyph(ipa if ord(c) < 0x300 else fallback, c))], 12, '音标和读音', out)
        with open(os.path.join(MVP_OUT, 'headwords.chars.txt'), encoding='utf-8') as f:
            headwords = {c for c in f.read() if 0x20 < ord(c) <= 0xFFFF}
        headwords |= ascii_chars
        for size in (20, 26, 32, 40):
            title = make_body(a.noto, a.jp, a.cn, size)
            latin = title
            if a.inter:
                latin = ImageFont.truetype(a.inter, size)
                latin.set_variation_by_name('SemiBold')
            title_glyphs = [g for c in headwords if (g := glyph(latin if c in ascii_chars else title, c))]
            emit(f'font{size}.h', title_glyphs, size, '词头（Inter SemiBold 与中日文字体）' if a.inter else '词头', out)
        if a.inter:
            head = ImageFont.truetype(a.inter, 24)
            head.set_variation_by_axes([24, 700])
            emit('font_inter24.h', [g for c in ascii_chars if (g := glyph(head, c))], 24, 'Inter Bold', out)
        return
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
