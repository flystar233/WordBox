"""生成嘉立创亚克力面板制作文件（只用标准库）。用法：python tools/acrylic_jlc.py
输出：
  cad/acrylic/acrylic-jlc.dxf          嘉立创面板编辑器导入：OUTLINE / WINDOW / PRINT_FRAME / WHITE_FRAME / TAPE_CUTOUT
  docs/enclosure/acrylic/acrylic-preview.svg  预览图（尺寸、边距、图层说明）

尺寸和 tools/enclosure_cad.py 同一套（正视图：屏朝自己、按键边朝上，USB 在右端；原点在板左下角，单位 mm）：
  外壳沉台 62.9 × 28.87 R0.7；板 = 沉台每边 -0.15 → 62.6 × 28.57 R0.55，厚 1.0（间隙 0.15，激光切 ±0.1 也好装）
  透明窗 47.5 × 23.67 R0.6（比外壳显示窗 47.9 × 24.07 每边小 0.2，白边盖住窗口切边）
  窗口中心在壳坐标 (26.35, 13.5)；板左下角在壳坐标 (-4.3, -0.335)
  正视时 x 是翻过来的（USB 端在右），换成板坐标：
  → 窗口 (8.25, 1.95)..(55.75, 25.62)：
    左边距 8.25 · 右边距 6.85（USB 端）· 下边距 1.95 · 上边距 2.95
背面丝印：除透明窗以外全部印白（白墨 3 遍，不透光）。DXF 是正视图，背面印刷让厂家镜像。
固定：0.15mm 双面胶（3M 9495LE 或同类），厂家按 TAPE_CUTOUT 模切并贴好；胶外边比板外形内缩 0.3。
"""
import math, os

# ── 板（= 沉台每边 -0.1）──
W, H, R = 62.6, 28.57, 0.55
# ── 透明窗（板坐标，左下角）──
WIN_X0, WIN_Y0 = 8.25, 1.95
WIN_W, WIN_H, WIN_R = 47.5, 23.67, 0.6
WIN_X1, WIN_Y1 = WIN_X0 + WIN_W, WIN_Y0 + WIN_H
# ── 背胶（0.15 双面胶，厂家按 TAPE_CUTOUT 模切）──
TAPE_T = 0.15      # 厚度，和 enclosure_cad.py 的 ACRY_GAP 一致
TAPE_IN = 0.3      # 胶内边离透明窗 0.3：藏在白墨后面，且比外壳窗口再外 0.1
TAPE_OUT = 0.3     # 胶外边比板外形内缩 0.3（下单备注；TAPE_CUTOUT 本身只画挖空）

assert abs((WIN_X1 - WIN_X0) - 47.5) < 1e-9
assert abs((WIN_Y1 - WIN_Y0) - 23.67) < 1e-9

BULGE90 = math.tan(math.radians(90) / 4)   # 逆时针 90° 圆弧的 bulge


def rrect_poly(x0, y0, x1, y1, r):
    """圆角矩形 → 闭合多段线顶点 [(x, y, bulge)]"""
    return [(x0 + r, y0, 0), (x1 - r, y0, BULGE90), (x1, y0 + r, 0), (x1, y1 - r, BULGE90),
            (x1 - r, y1, 0), (x0 + r, y1, BULGE90), (x0, y1 - r, 0), (x0, y0 + r, BULGE90)]


def frame_pieces():
    """白框拆成 4 块不带洞的实心形状（嘉立创编辑器不认洞：外形套窗口导进去整块都填满了）。

    拼法像一个四方块：左右竖条是**整高**，上下横条夹在两根竖条**中间**（x 从 x0 到 x1）。
    只有横条两端踩着竖条的中段、没有拐角；四块的边互相不共用、不重叠，编辑器不会画成双线，
    也不会留下把窗口和外面连起来的缝。窗口四角是直角，R0.6 的小圆角拼不出来。"""
    x0, y0, x1, y1 = WIN_X0, WIN_Y0, WIN_X1, WIN_Y1
    return [
        # 左条（USB 端，外侧两个圆角），整高
        [(R, 0, 0), (x0, 0, 0), (x0, H, 0), (R, H, BULGE90), (0, H - R, 0), (0, R, BULGE90)],
        # 右条，整高
        [(x1, 0, 0), (W - R, 0, BULGE90), (W, R, 0), (W, H - R, BULGE90), (W - R, H, 0), (x1, H, 0)],
        # 上条（夹在左右条之间）
        [(x0, y1, 0), (x1, y1, 0), (x1, H, 0), (x0, H, 0)],
        # 下条（夹在左右条之间）
        [(x0, 0, 0), (x1, 0, 0), (x1, y0, 0), (x0, y0, 0)],
    ]


def dxf_poly(path, layers):
    """写 R12 DXF：每层若干条闭合 POLYLINE，圆角用 bulge；不带文字。"""
    out = ['0', 'SECTION', '2', 'HEADER', '9', '$ACADVER', '1', 'AC1009',
           '9', '$INSUNITS', '70', '4', '0', 'ENDSEC',
           '0', 'SECTION', '2', 'TABLES', '0', 'TABLE', '2', 'LAYER', '70', str(len(layers))]
    for i, name in enumerate(layers):
        out += ['0', 'LAYER', '2', name, '70', '0', '62', str(i + 1), '6', 'CONTINUOUS']
    out += ['0', 'ENDTAB', '0', 'ENDSEC', '0', 'SECTION', '2', 'ENTITIES']
    for name, polys in layers.items():
        for pts in polys:
            out += ['0', 'POLYLINE', '8', name, '66', '1', '10', '0', '20', '0', '30', '0', '70', '1']
            for x, y, b in pts:
                out += ['0', 'VERTEX', '8', name, '10', f'{x:.3f}', '20', f'{y:.3f}', '30', '0']
                if b:
                    out += ['42', f'{b:.6f}']
            out += ['0', 'SEQEND', '8', name]
    out += ['0', 'ENDSEC', '0', 'EOF']
    with open(path, 'w', encoding='ascii', newline='\r\n') as f:
        f.write('\n'.join(out) + '\n')


def tape_cutout_poly():
    """背胶挖空 = 透明窗外扩 TAPE_IN 的圆角矩形；胶其余部分贴满板背面（外边按 TAPE_OUT 内缩）"""
    return rrect_poly(WIN_X0 - TAPE_IN, WIN_Y0 - TAPE_IN, WIN_X1 + TAPE_IN, WIN_Y1 + TAPE_IN,
                      WIN_R + TAPE_IN)


# ── 预览 SVG ──
def preview_svg():
    S = 10                      # px / mm
    MX, MY = 86, 96             # 板左下角在画布上的位置（y 向下，板顶 = MY）
    CW, CH = 860, 600
    INK, SUB, CUT, WINC, DIM = '#2B2A27', '#77746C', '#D0352B', '#2C6FB7', '#5B6B7A'
    o = []

    def t(x, y, s, size=12, fill=SUB, anchor='start', weight=400):
        o.append(f'<text x="{x:.2f}" y="{y:.2f}" font-size="{size}" fill="{fill}" '
                 f'text-anchor="{anchor}" font-weight="{weight}">{s}</text>')

    def dim_h(x0, x1, y, label, color=DIM):
        o.append(f'<path d="M{x0:.2f},{y:.2f}H{x1:.2f}M{x0:.2f},{y - 4:.2f}v8M{x1:.2f},{y - 4:.2f}v8" '
                 f'stroke="{color}" stroke-width="0.8" fill="none"/>')
        o.append(f'<rect x="{(x0 + x1) / 2 - 18:.2f}" y="{y - 9:.2f}" width="36" height="14" rx="3" fill="#ECEBE7"/>')
        t((x0 + x1) / 2, y + 1.5, label, 11, color, 'middle', 600)

    def dim_v(x, y0, y1, label, color=DIM):
        o.append(f'<path d="M{x:.2f},{y0:.2f}V{y1:.2f}M{x - 4:.2f},{y0:.2f}h8M{x - 4:.2f},{y1:.2f}h8" '
                 f'stroke="{color}" stroke-width="0.8" fill="none"/>')
        o.append(f'<rect x="{x - 18:.2f}" y="{(y0 + y1) / 2 - 8:.2f}" width="36" height="14" rx="3" fill="#ECEBE7"/>')
        t(x, (y0 + y1) / 2 + 2, label, 11, color, 'middle', 600)

    px = lambda x: MX + x * S          # mm → 画布 x
    py = lambda y: MY + (H - y) * S    # mm（y 向上）→ 画布 y（向下）

    # 标题
    t(MX, 42, '亚克力面板 · 正视图（从正面看，USB 在右）', 22, INK, 'start', 700)
    t(MX, 64, f'{W} × {H} × 1.0 mm · 四角 R{R} · 透明 PMMA · 背面丝印白框', 13, SUB)

    # 阴影 + 板
    o.append(f'<rect x="{MX + 4}" y="{MY + 5}" width="{W * S}" height="{H * S}" rx="{R * S}" fill="#000" opacity=".10"/>')
    o.append(f'<rect x="{MX}" y="{MY}" width="{W * S}" height="{H * S}" rx="{R * S}" '
             f'fill="#FDFDFB" stroke="{CUT}" stroke-width="1.2"/>')

    # 透明窗
    wx, wy = px(WIN_X0), py(WIN_Y1)
    o.append(f'<rect x="{wx:.2f}" y="{wy:.2f}" width="{WIN_W * S}" height="{WIN_H * S}" rx="{WIN_R * S}" '
             f'fill="#DCE8F4" stroke="{WINC}" stroke-width="1" stroke-dasharray="7 4"/>')

    # 背胶挖空（透明窗外 0.3，绿色虚线）
    tx, ty = px(WIN_X0 - TAPE_IN), py(WIN_Y1 + TAPE_IN)
    o.append(f'<rect x="{tx:.2f}" y="{ty:.2f}" width="{(WIN_W + 2 * TAPE_IN) * S}" height="{(WIN_H + 2 * TAPE_IN) * S}" '
             f'rx="{(WIN_R + TAPE_IN) * S}" fill="none" stroke="#3E8E5A" stroke-width="1" stroke-dasharray="5 3"/>')

    # 窗口尺寸（蓝色，画在窗口内）
    xc, yc = px((WIN_X0 + WIN_X1) / 2), py((WIN_Y0 + WIN_Y1) / 2)
    dim_h(px(WIN_X0), px(WIN_X1), wy + WIN_H * S - 18, f'{WIN_W}', WINC)
    dim_v(px(WIN_X1) - 18, wy, py(WIN_Y0), f'{WIN_H}', WINC)

    # 外形尺寸
    dim_h(MX, MX + W * S, MY + H * S + 26, f'{W}')
    dim_v(MX + W * S + 30, MY, MY + H * S, f'{H}')

    # 边距标注（窗口 → 板边）
    t(px(WIN_X0 / 2), py(WIN_Y1) - 6, f'{WIN_X0:.2f}', 10, DIM, 'middle')
    t(px((WIN_X1 + W) / 2), py(WIN_Y1) - 6, f'{W - WIN_X1:.2f}', 10, DIM, 'middle')
    t(px((WIN_X0 + WIN_X1) / 2), py(WIN_Y0) + 13, f'下 {WIN_Y0:.2f}', 10, DIM, 'middle')
    t(px((WIN_X0 + WIN_X1) / 2), py(WIN_Y1) - 10, f'上 {H - WIN_Y1:.2f}', 10, DIM, 'middle')

    # USB 端标记
    o.append(f'<path d="M{MX + W * S + 18:.2f},{py(H / 2):.2f}h14" stroke="{INK}" stroke-width="1"/>')
    t(MX + W * S + 42, py(H / 2) + 4, 'USB', 11, INK, 'start', 600)

    # 角落半径引线
    o.append(f'<path d="M{MX + 2:.2f},{MY + 2:.2f}L{MX - 26:.2f},{MY - 18:.2f}" stroke="{DIM}" stroke-width="0.7"/>')
    t(MX - 28, MY - 20, f'R{R}', 10, DIM, 'end')

    # 说明
    y0 = MY + H * S + 58
    t(MX, y0, f'透明窗 {WIN_W} × {WIN_H}，四角 R{WIN_R}；白框 = 板背面除透明窗全部印白（白墨 3 遍，不透光）。', 12, INK)
    t(MX, y0 + 20, f'边距：左 {WIN_X0:.2f} · 右 {W - WIN_X1:.2f}（USB 端）· 下 {WIN_Y0:.2f} · 上 {H - WIN_Y1:.2f}。图纸为正视图，背面印刷请厂家镜像。', 12, SUB)
    t(MX, y0 + 40, '背胶：0.15mm 双面胶（3M 9495LE 或同类），厂家按 TAPE_CUTOUT 模切并贴好；胶外边比板外形内缩 0.3。', 12, SUB)

    # 图例
    ly = y0 + 74
    o.append(f'<path d="M{MX},{ly}h22" stroke="{CUT}" stroke-width="1.2"/>')
    t(MX + 28, ly + 4, 'OUTLINE  切外形', 11, INK)
    o.append(f'<rect x="{MX + 170}" y="{ly - 7}" width="22" height="14" rx="2" fill="#DCE8F4" stroke="{WINC}" stroke-width="1" stroke-dasharray="5 3"/>')
    t(MX + 198, ly + 4, 'WINDOW  透明窗', 11, INK)
    o.append(f'<rect x="{MX + 340}" y="{ly - 7}" width="22" height="14" rx="2" fill="#FDFDFB" stroke="#B9B4A8" stroke-width="1"/>')
    t(MX + 368, ly + 4, 'PRINT_FRAME / WHITE_FRAME  白框 4 块', 11, INK)
    ly2 = ly + 24
    o.append(f'<rect x="{MX}" y="{ly2 - 7}" width="22" height="14" rx="2" fill="none" stroke="#3E8E5A" stroke-width="1" stroke-dasharray="5 3"/>')
    t(MX + 28, ly2 + 4, 'TAPE_CUTOUT  背胶挖空（0.15 双面胶，厂家模切贴好）', 11, INK)

    return (f'<svg xmlns="http://www.w3.org/2000/svg" width="{CW}" height="{CH}" viewBox="0 0 {CW} {CH}" '
            f'font-family="Microsoft YaHei, PingFang SC, Noto Sans SC, sans-serif">'
            f'<rect width="{CW}" height="{CH}" fill="#ECEBE7"/>' + ''.join(o) + '</svg>')


here = os.path.dirname(os.path.abspath(__file__))
root = os.path.dirname(here)
cad_dir = os.path.join(root, 'cad', 'acrylic')
doc_dir = os.path.join(root, 'docs', 'enclosure', 'acrylic')
os.makedirs(cad_dir, exist_ok=True)
os.makedirs(doc_dir, exist_ok=True)

dxf_poly(os.path.join(cad_dir, 'acrylic-jlc.dxf'), {
    'OUTLINE': [rrect_poly(0, 0, W, H, R)],
    'WINDOW': [rrect_poly(WIN_X0, WIN_Y0, WIN_X1, WIN_Y1, WIN_R)],
    'PRINT_FRAME': frame_pieces(),
    'WHITE_FRAME': frame_pieces(),
    'TAPE_CUTOUT': [tape_cutout_poly()],
})

with open(os.path.join(doc_dir, 'acrylic-preview.svg'), 'w', encoding='utf-8') as f:
    f.write(preview_svg())

print(f'板 {W} × {H} R{R}，厚 1.0')
print(f'窗口 {WIN_W} × {WIN_H} R{WIN_R}，左下角 ({WIN_X0:.2f}, {WIN_Y0:.2f})')
print(f'边距：左 {WIN_X0:.2f} · 右 {W - WIN_X1:.2f} · 下 {WIN_Y0:.2f} · 上 {H - WIN_Y1:.2f}')
print(f'背胶：{TAPE_T}mm 双面胶，挖空 {WIN_W + 2 * TAPE_IN:.2f} × {WIN_H + 2 * TAPE_IN:.2f}（窗口外扩 {TAPE_IN}），外边比板外形内缩 {TAPE_OUT}')
print('输出 cad/acrylic/acrylic-jlc.dxf、docs/enclosure/acrylic/acrylic-preview.svg')
