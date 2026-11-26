# 从嘉立创 EDA 的导出文件生成 data/eda/placement.json，布局草图（layout.js）和外壳示意图都读它
# 用法：python tools/eda_import.py <坐标文件 PickAndPlace_*.xlsx> <PCB 导出 PCB_*.pdf> [输出文件名]
#   输出文件名默认 placement.json（三按键版）；拨杆版用 placement_jog.json，两个版本各存一份
#   需要 pymupdf（pip install pymupdf）。PDF 是 EDA "导出 → PDF"、按层分页、1:1 的那种：
#   第 1 页顶层装配（器件外框 + 位号），第 2 页底层装配（镜像），第 3 页顶层铜 + 丝印
# 坐标：原点在板子左下角，y 朝上，单位 mm（EDA 原点在左上角、y 朝下，这里换过来）
import json, math, os, re, sys, zipfile
from datetime import date
import pymupdf

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
PT = 25.4 / 72          # PDF 点 → mm
PURPLE = (0.75, 0.5, 0.75)
# 定位孔孔径：PDF 里只有孔外面画的丝印圈（ø2.6），没有孔本身的轮廓，孔径按 EDA 里的实际值写在这里（11-17：半径 1.1）
HOLE_D = 2.2


def read_xlsx(path):
    """读 xlsx 第一张表（不依赖 openpyxl）：返回 [表头, 行...]"""
    z = zipfile.ZipFile(path)
    ss = []
    if 'xl/sharedStrings.xml' in z.namelist():
        for si in re.findall(r'<si>(.*?)</si>', z.read('xl/sharedStrings.xml').decode('utf-8'), re.S):
            ss.append(''.join(re.findall(r'<t[^>]*>(.*?)</t>', si, re.S)))
    rows = []
    for row in re.findall(r'<row[^>]*>(.*?)</row>', z.read('xl/worksheets/sheet1.xml').decode('utf-8'), re.S):
        cells = {}
        for col, attr, body in re.findall(r'<c r="([A-Z]+)\d+"([^>]*?)(?:/>|>(.*?)</c>)', row, re.S):
            n = 0
            for ch in col:
                n = n * 26 + ord(ch) - 64
            v = re.search(r'<v>(.*?)</v>', body or '', re.S)
            t = re.search(r'<t[^>]*>(.*?)</t>', body or '', re.S)
            cells[n - 1] = (ss[int(v.group(1))] if 't="s"' in attr else v.group(1)) if v else (t.group(1) if t else '')
        rows.append([cells.get(i, '') for i in range(max(cells) + 1)] if cells else [])
    return rows


def frame(page, color):
    """板框：四个角的圆弧（外包 2r × 2r）→ 板子在这一页上的范围（mm）和圆角半径"""
    arcs = [d['rect'] for d in page.get_drawings()
            if d.get('color') == color and len(d['items']) == 1 and d['items'][0][0] == 'c']
    x0 = min(r.x0 for r in arcs) * PT; x1 = max(r.x1 for r in arcs) * PT
    y0 = min(r.y0 for r in arcs) * PT; y1 = max(r.y1 for r in arcs) * PT
    return x0, y0, x1, y1, round(arcs[0].width * PT, 2)


def segments(page, to_board):
    """页面上的黑色细线（器件外框）→ 板子坐标的线段"""
    out = []
    for d in page.get_drawings():
        if d.get('color') != (0.0, 0.0, 0.0):
            continue
        for it in d['items']:
            if it[0] == 'l':
                a, b = to_board(it[1].x * PT, it[1].y * PT), to_board(it[2].x * PT, it[2].y * PT)
                out.append((*a, *b))
    return out


def boxes(segs):
    """端点相连的线段聚成一组，每组的外包框就是一个器件的外框"""
    par = list(range(len(segs)))

    def f(i):
        while par[i] != i:
            par[i] = par[par[i]]
            i = par[i]
        return i
    seen = {}
    for i, s in enumerate(segs):
        for q in ((round(s[0], 2), round(s[1], 2)), (round(s[2], 2), round(s[3], 2))):
            if q in seen:
                par[f(i)] = f(seen[q])
            else:
                seen[q] = i
    groups = {}
    for i, s in enumerate(segs):
        groups.setdefault(f(i), []).append(s)
    res = []
    for g in groups.values():
        xs = [v for s in g for v in (s[0], s[2])]
        ys = [v for s in g for v in (s[1], s[3])]
        res.append([min(xs), min(ys), max(xs), max(ys)])
    return res


def main():
    xlsx, pdf = sys.argv[1], sys.argv[2]
    out_name = sys.argv[3] if len(sys.argv) > 3 else 'placement.json'
    doc = pymupdf.open(pdf)
    # 第 1 页（顶层装配）定板子大小
    fx0, fy0, fx1, fy1, rad = frame(doc[0], PURPLE)
    W, H = round(fx1 - fx0, 2), round(fy1 - fy0, 2)
    top = lambda x, y: (x - fx0, fy1 - y)                                    # 顶层：直接平移，y 翻过来
    bx0, by0, bx1, by1, _ = frame(doc[1], PURPLE)
    bot = lambda x, y: (bx1 - x, by1 - y)                                    # 底层：镜像
    box_top, box_bot = boxes(segments(doc[0], top)), boxes(segments(doc[1], bot))

    rows = read_xlsx(xlsx)
    head = rows[0]
    col = {k: head.index(k) for k in ('Designator', 'Device', 'Footprint', 'Mid X', 'Mid Y', 'Layer', 'Rotation')}
    num = lambda s: float(str(s).replace('mm', ''))
    recs = [r for r in rows[1:] if r and r[col['Designator']]]
    # 坐标文件是相对 EDA 原点的；原点不一定在板子左上角（11-24 的 PCB2 就挪过）。
    # 每个器件和同一层的每个外框中心配一对，算出偏移，取出现最多的那个（大部分器件外框是居中的）
    raw = [(num(r[col['Mid X']]), H + num(r[col['Mid Y']]), r[col['Layer']].upper().startswith('B')) for r in recs]
    votes = {}
    for x, y, b in raw:
        for q in (box_bot if b else box_top):
            k = (round(((q[0] + q[2]) / 2 - x) / 0.05) * 0.05, round(((q[1] + q[3]) / 2 - y) / 0.05) * 0.05)
            votes[k] = votes.get(k, 0) + 1
    ox, oy = max(votes, key=votes.get) if votes else (0, 0)
    if abs(ox) < 0.06 and abs(oy) < 0.06:
        ox = oy = 0.0
    else:
        print(f'坐标文件的原点不在板角：整体平移 ({ox:+.2f}, {oy:+.2f})mm（{votes[(ox, oy)]} 个器件对上）')
    parts, missing = [], []
    for r in recs:
        ref = r[col['Designator']]
        x, y = num(r[col['Mid X']]) + ox, H + num(r[col['Mid Y']]) + oy
        side = 'B' if r[col['Layer']].upper().startswith('B') else 'T'
        cand = [b for b in (box_bot if side == 'B' else box_top) if b[0] - 0.05 <= x <= b[2] + 0.05 and b[1] - 0.05 <= y <= b[3] + 0.05]
        if not cand:
            missing.append(ref)
        b = min(cand, key=lambda b: (b[2] - b[0]) * (b[3] - b[1])) if cand else [x - 0.5, y - 0.5, x + 0.5, y + 0.5]
        parts.append({'ref': ref, 'device': r[col['Device']], 'footprint': r[col['Footprint']], 'x': round(x, 3), 'y': round(y, 3),
                      'rot': int(float(r[col['Rotation']] or 0)), 'side': side, 'box': [round(v, 2) for v in b]})
    # 只重新导出了坐标文件、PDF 还是旧的时，挪过的器件在 PDF 里还是旧外框（或者套到别的框上）。
    # 外框中心离器件中心 > 0.3、而同封装的其他器件外框都是居中的（< 0.1），就按同封装器件的外框尺寸，在新位置重新框
    off = lambda p: math.hypot((p['box'][0] + p['box'][2]) / 2 - p['x'], (p['box'][1] + p['box'][3]) / 2 - p['y'])
    fixed = []
    for p in parts:
        if off(p) <= 0.3 and p['ref'] not in missing:           # 没找到外框的（挪到了 PDF 里空着的地方）也重新框
            continue
        same = [q for q in parts if q is not p and q['footprint'] == p['footprint'] and off(q) < 0.1 and q['ref'] not in missing]
        if not same:
            continue
        q = same[0]
        w, h = q['box'][2] - q['box'][0], q['box'][3] - q['box'][1]
        if (p['rot'] - q['rot']) % 180:
            w, h = h, w
        p['box'] = [round(v, 2) for v in (p['x'] - w / 2, p['y'] - h / 2, p['x'] + w / 2, p['y'] + h / 2)]
        fixed.append(p['ref'])
        if p['ref'] in missing:
            missing.remove(p['ref'])
    if fixed:
        print(f'！这些器件的 PDF 外框和坐标对不上（PDF 可能没跟着重新导出），按同封装器件的外框尺寸重新框：{fixed}')

    # 第 3 页（顶层铜 + 丝印）：定位孔、电池和喇叭的焊盘（坐标表里没有）
    p3 = doc[2]
    tx0, ty0, tx1, ty1, _ = frame(p3, (0.0, 0.0, 0.0))
    t3 = lambda x, y: (x - tx0, ty1 - y)
    holes, pads = [], []
    inside = lambda x, y: any(p['box'][0] <= x <= p['box'][2] and p['box'][1] <= y <= p['box'][3] for p in parts)
    for d in p3.get_drawings():
        r = d['rect']
        w, h = r.width * PT, r.height * PT
        cx, cy = t3((r.x0 + r.x1) / 2 * PT, (r.y0 + r.y1) / 2 * PT)
        nc = sum(1 for it in d['items'] if it[0] == 'c')
        # 定位孔：孔外面的丝印圈（只描边的整圆，4 段以上圆弧，不在板角），取圆心；孔径用上面的 HOLE_D
        if d.get('type') == 's' and nc >= 4 and abs(w - h) < 0.05 and 1.5 < w < 4.5:
            if not any(abs(cx - q['x']) < 0.1 and abs(cy - q['y']) < 0.1 for q in holes):
                holes.append({'x': round(cx, 2), 'y': round(cy, 2), 'd': HOLE_D, 'silk': round(w, 2)})
        # 长圆焊盘（插件孔）：实心、两头半圆，不在任何器件外框里（USB 座的固定脚在 USB0 框里）
        elif d.get('type') == 'f' and nc >= 2 and max(w, h) > 2.5 and 0.8 < min(w, h) < 2.0 and not inside(cx, cy):
            pads.append({'x': round(cx, 2), 'y': round(cy, 2), 'w': round(w, 2), 'h': round(h, 2)})
    # 焊盘按丝印 "+" "-" 定极性；两两成对，左边一对是电池（BT），右边一对是喇叭（SPK）
    labels = [(w[4].replace('−', '-'),) + t3((w[0] + w[2]) / 2 * PT, (w[1] + w[3]) / 2 * PT) for w in p3.get_text('words') if w[4] in '+-−']
    pads.sort(key=lambda q: q['x'])
    pairs = [pads[i:i + 2] for i in range(0, len(pads), 2)]
    for name, pair in zip(('BT', 'SPK'), pairs):
        near = lambda q: [l for l in labels if (l[1] - q['x']) ** 2 + (l[2] - q['y']) ** 2 < 4 ** 2]
        if all(near(q) for q in pair):
            for q in pair:
                s = min(near(q), key=lambda l: (l[1] - q['x']) ** 2 + (l[2] - q['y']) ** 2)[0]
                q['ref'] = name + ('+' if s == '+' else '−')
        else:                                                                # 旁边没有 +/− 丝印：按左负右正
            for q, s in zip(pair, '−+'):
                q['ref'] = name + s
            print(f'！{name} 焊盘旁边没有 +/− 丝印，按左负右正：{[(q["ref"], q["x"]) for q in pair]}')
    if len(pads) != 4 or len({q.get('ref') for q in pads}) != 4:
        print('！电池 / 喇叭焊盘没认全：', pads)

    out = {'source': {'xlsx': os.path.basename(xlsx), 'pdf': os.path.basename(pdf), 'imported': date.today().isoformat()},
           'board': {'w': W, 'h': H, 'r': rad}, 'parts': parts, 'holes': sorted(holes, key=lambda q: -q['y']), 'pads': pads}
    dst = os.path.join(ROOT, 'data', 'eda', out_name)
    os.makedirs(os.path.dirname(dst), exist_ok=True)
    with open(dst, 'w', encoding='utf-8') as f:
        json.dump(out, f, ensure_ascii=False, indent=1)
    print(f'板子 {W} × {H}，圆角 {rad}；器件 {len(parts)} 个（没找到外框：{missing or "无"}）；定位孔 {len(holes)} 个；焊盘 {[q.get("ref") for q in pads]}')
    print('输出', os.path.relpath(dst, ROOT))


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    main()
