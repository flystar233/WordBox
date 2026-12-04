# 拨杆版整机效果图：python tools/render.py → docs/enclosure/jog/front.png、back.png、lever.png，
#   三张拼起来的 overview.png，爆炸图 exploded.png，和亚克力面板单独的 acrylic.png
# 三按键版：python tools/render.py --3key → docs/enclosure/3key/ 下同名文件（开关特写叫 keys.png）
# 几何直接用 enclosure_cad.py --jog 生成的前壳、后盖和假的屏、开关（和导出的 STL 是同一套），VTK 离屏渲染；
# 屏上贴 docs/screens/1-word.png 的显示区（tools/screens.js 画的真实单词页）。
# 要 cadquery（带 vtk）和 Pillow，用 Python 3.11：C:\Users\LucianXu\AppData\Local\Programs\Python\Python311\python.exe
# 拿在手里（屏朝自己、按键边在上，USB 在右端，开关在上边靠左）：+y 朝上、−x 朝右；屏上图片的上沿对着按键那条长边（y 大）
import os, sys
KEY3 = '--3key' in sys.argv                    # 默认出拨杆版；加 --3key 出三按键版（文件名带 3key）
sys.argv = [sys.argv[0]] + ([] if KEY3 else ['--jog'])
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import enclosure_cad as ec
SHOT = '3key' if KEY3 else 'jog'        # 输出文件夹 docs/enclosure/<SHOT>/
import cadquery as cq
import vtk
from PIL import Image

ROOT = ec.ROOT
OUT = os.path.join(ROOT, 'docs', 'enclosure', SHOT)
os.makedirs(OUT, exist_ok=True)
W, H = 1800, 1100

COL = {                      # 颜色（0～1）
    'shell': (0.945, 0.935, 0.910), 'cover': (0.915, 0.905, 0.880), 'bezel': (0.12, 0.13, 0.14),
    'sw': (0.72, 0.74, 0.76), 'lever': (0.95, 0.92, 0.84), 'usb': (0.66, 0.68, 0.70),
    'acry': (0.985, 0.985, 0.980), 'glass': (0.86, 0.90, 0.94)}


def acrylic_actors(z=0.0):
    """亚克力面板：白底丝印（不透明，挖掉显示区）+ 显示窗那块的玻璃（半透明）；z 负值用于爆炸图把它拉到前面"""
    print_, win = ec.acrylic(z)
    if print_ is None:
        return []
    glass = actor(poly(win), COL['glass'], spec=0.85, power=90)
    glass.GetProperty().SetOpacity(0.08)
    return [actor(poly(print_), COL['acry'], spec=0.14, power=24, amb=0.38), glass]


def poly(shape):
    """cadquery 形体 → 带法线的 vtkPolyData（锐边保持分开，倒角、圆角看得出来）"""
    shape = shape.val() if hasattr(shape, 'val') else shape
    pd = shape.toVtkPolyData(0.01, 0.1)
    n = vtk.vtkPolyDataNormals()
    n.SetInputData(pd)
    n.SetFeatureAngle(35)
    n.SplittingOn()
    n.Update()
    return n.GetOutput()


def actor(pd, color, spec=0.25, power=25, amb=0.12):
    m = vtk.vtkPolyDataMapper()
    m.SetInputData(pd)
    a = vtk.vtkActor()
    a.SetMapper(m)
    p = a.GetProperty()
    p.SetColor(*color)
    p.SetInterpolationToPhong()
    p.SetAmbient(amb)
    p.SetDiffuse(0.85 if amb <= 0.2 else 0.85 - (amb - 0.12) * 0.6)
    p.SetSpecular(spec)
    p.SetSpecularPower(power)
    return a


def screen_texture():
    """从演示图里裁出屏的显示区（深色边框里面那块），存成临时 PNG"""
    im = Image.open(os.path.join(ROOT, 'docs', 'screens', '1-word.png')).convert('RGB')
    w, h = im.size
    dark = lambda p: sum(p) < 200
    row, col = h // 2, w // 2
    xs = [x for x in range(w) if dark(im.getpixel((x, row)))]
    ys = [y for y in range(h) if dark(im.getpixel((col, y)))]
    # 边框是左右、上下最外面的两段深色；显示区在它们里面
    x0 = next(x for x in range(xs[0], w) if not dark(im.getpixel((x, row))))
    x1 = next(x for x in range(xs[-1], 0, -1) if not dark(im.getpixel((x, row))))
    y0 = next(y for y in range(ys[0], h) if not dark(im.getpixel((col, y))))
    y1 = next(y for y in range(ys[-1], 0, -1) if not dark(im.getpixel((col, y))))
    path = os.path.join(OUT, '_screen_tex.png')
    im.crop((x0, y0, x1 + 1, y1 + 1)).save(path)
    return path


def screen_actor():
    """显示区：贴图对齐亚克力透明窗内，避免窗框裁切顶栏与页脚"""
    cx0 = -ec.sx + ec.DISP_EDGE + ec.WIN_GROW_L + 0.25
    cx1 = -ec.sx + ec.DISP_EDGE + ec.DISP_W - 0.25
    cy0, cy1 = ec.PCB_H / 2 - ec.DISP_H / 2 + 0.35, ec.PCB_H / 2 + ec.DISP_H / 2 - 0.35
    z = ec.Z_SCR - 0.01
    ps = vtk.vtkPlaneSource()
    ps.SetOrigin(cx1, cy0, z)        # 贴图左下角 = 拿在手里时显示区左下（按键边 y 大在上，x 大在左）
    ps.SetPoint1(cx0, cy0, z)        # 右下
    ps.SetPoint2(cx1, cy1, z)        # 左上
    rd = vtk.vtkPNGReader()
    tex_path = screen_texture()
    rd.SetFileName(tex_path)
    t = vtk.vtkTexture()
    t.SetInputConnection(rd.GetOutputPort())
    t.InterpolateOn()
    m = vtk.vtkPolyDataMapper()
    m.SetInputConnection(ps.GetOutputPort())
    a = vtk.vtkActor()
    a.SetMapper(m)
    a.SetTexture(t)
    p = a.GetProperty()
    p.SetAmbient(0.58)
    p.SetDiffuse(0.42)
    p.SetSpecular(0.04)
    rd.Update()
    os.remove(tex_path)
    return a


def scene():
    shell, cov = ec.front(), ec.cover()
    d = ec.dummies()
    acts = [actor(poly(shell), COL['shell']), actor(poly(cov), COL['cover']),
            actor(poly(d['屏']), COL['bezel'], spec=0.4, power=50),
            actor(poly(d['USB0']), COL['usb'], spec=0.6, power=50), screen_actor(),
            actor(poly(d['PCB']), (0.13, 0.36, 0.22), spec=0.3),   # 开关扇形两边的空当、USB 口里看得到 PCB
            actor(poly(d['喇叭']), (0.16, 0.16, 0.17), spec=0.2)]   # 后盖出声孔里看到的是喇叭
    acts += acrylic_actors()                        # 面板最后加：透明窗要盖在屏贴图上
    if KEY3:
        for b in ec.buttons():                     # 三按键版：国际橙按键
            acts.append(actor(poly(b), (0.94, 0.42, 0.16), spec=0.22, power=28))
    else:
        body, lever = ec.jog_switch()              # 底座（不锈钢盖）+ 拨柄（扇形塑料条和拨杆一体，本色尼龙）
        sh = ec.jog_shutter()                      # 滑动盖板（独立件，橙色）
        acts += [actor(poly(body), COL['sw'], spec=0.6, power=50), actor(poly(lever), COL['lever']),
                 actor(poly(sh), (0.94, 0.42, 0.16), spec=0.22, power=28)]
    return acts


def render(acts, name, focal, direction, dist, up, angle=26, size=(W, H), points=(), head=False, ssao=False):
    """渲染一张存成 docs/enclosure/<SHOT>/<name>；关掉产生斜条纹的 SSAO，用柔白画室灯与 2x 超采样抗锯齿"""
    ren = vtk.vtkRenderer()
    for a in acts:
        ren.AddActor(a)
    ren.GradientBackgroundOn()
    ren.SetBackground(0.935, 0.945, 0.958)
    ren.SetBackground2(0.992, 0.994, 0.998)
    kit = vtk.vtkLightKit()
    kit.SetKeyLightIntensity(0.92)
    kit.SetKeyToFillRatio(2.6)
    kit.SetKeyToBackRatio(3.2)
    kit.AddLightsToRenderer(ren)
    ren.SetTwoSidedLighting(True)
    if head:
        hl = vtk.vtkLight()
        hl.SetLightTypeToHeadlight()
        hl.SetIntensity(0.35)
        ren.AddLight(hl)
    ren.SetUseFXAA(True)
    if ssao:
        try:
            ren.SetUseSSAO(True)
            ren.SetSSAORadius(1.4)
            ren.SetSSAOBias(0.18)
            ren.SetSSAOKernelSize(128)
        except AttributeError:
            pass
    cam = ren.GetActiveCamera()
    n = sum(v * v for v in direction) ** 0.5
    cam.SetFocalPoint(*focal)
    cam.SetPosition(*[f + dist * v / n for f, v in zip(focal, direction)])
    cam.SetViewUp(*up)
    cam.SetViewAngle(angle)
    cam.OrthogonalizeViewUp()
    ren.ResetCameraClippingRange()
    win = vtk.vtkRenderWindow()
    win.SetOffScreenRendering(1)
    win.SetSize(size[0] * 2, size[1] * 2)
    win.SetMultiSamples(0)
    win.AddRenderer(ren)
    win.Render()
    pix = []
    for p in points:
        c = vtk.vtkCoordinate()
        c.SetCoordinateSystemToWorld()
        c.SetValue(*p)
        dx, dy = c.GetComputedDoubleDisplayValue(ren)
        pix.append((dx / 2, size[1] - dy / 2))
    grab = vtk.vtkWindowToImageFilter()
    grab.SetInput(win)
    grab.SetInputBufferTypeToRGB()
    grab.ReadFrontBufferOff()
    grab.Update()
    raw_path = os.path.join(OUT, '_raw_' + os.path.basename(name))
    wr = vtk.vtkPNGWriter()
    wr.SetFileName(raw_path)
    wr.SetInputConnection(grab.GetOutputPort())
    wr.Write()
    win.Finalize()
    path = os.path.join(OUT, name)
    Image.open(raw_path).resize(size, Image.LANCZOS).save(path, optimize=True)
    os.remove(raw_path)
    print('输出', os.path.relpath(path, ROOT))
    return pix


# ───────── 外壳爆炸图（只有前壳、后盖、4 颗螺丝，不加文字）─────────
EX = {'后盖': 26, '竖螺丝': 40, '横螺丝': 12, '亚克力': -40}   # 后盖、左端竖螺丝沿 z 拉开多少；右端横螺丝沿 +x 拉出多少；亚克力往正面前方拉


def screw(length):
    """M2 沉头螺丝：头朝 +z、头顶在 z = 0；90° 沉头 ø3.8，杆 ø2，总长 length，头上十字槽"""
    hh = (3.8 - 2.0) / 2
    s = cq.Workplane('XY').add(cq.Solid.makeCone(1.0, 1.9, hh, cq.Vector(0, 0, -hh)))
    s = s.union(ec.cyl(0, 0, -length, -hh + 0.01, 2.0))
    return s.cut(ec.box(-1.2, -0.22, -0.7, 1.2, 0.22, 0.1)).cut(ec.box(-0.22, -1.2, -0.7, 0.22, 1.2, 0.1))


def exploded():
    """外壳爆炸图：后盖沿厚度方向拉开，左端两颗 M2 × 6 竖螺丝在后盖上方，右端两颗 M2 × 5 横螺丝往右拉出；
    按钮（或拨杆帽子 + 滑盖）沿 +y 拉出来；从按键那条长边的斜上方看（看得到前壳里面、开关槽和后盖外面）"""
    shell, cov = ec.front(), ec.cover()
    metal = (0.32, 0.33, 0.35)
    acts = [actor(poly(shell), COL['shell']), actor(poly(cov.translate((0, 0, EX['后盖']))), COL['cover'])]
    if KEY3:
        for b in ec.buttons():                        # 三个按钮沿 +y 拉出（装的时候从里面塞进孔里）
            acts.append(actor(poly(b.translate((0, 13, 0))), (0.95, 0.55, 0.2), spec=0.25))
    else:
        acts.append(actor(poly(ec.jog_cap().translate((0, 12, 0))), COL['lever']))
        acts.append(actor(poly(ec.jog_shutter().translate((0, 5, 0))), (0.90, 0.55, 0.25)))
    for x, y in ec.SCREWS:
        acts.append(actor(poly(screw(6.0).translate((x, y, ec.Z_TOP + EX['竖螺丝']))), metal, spec=0.8, power=60))
    for y, _, _ in ec.RSCREW:
        s = screw(5.0).rotate((0, 0, 0), (0, 1, 0), 90).translate((ec.XW1 + EX['横螺丝'], y, ec.RSCREW_Z))
        acts.append(actor(poly(s), metal, spec=0.8, power=60))
    acts += acrylic_actors(EX['亚克力'])             # 亚克力往正面前方拉开，看得到白底丝印和显示窗
    cx, cy = (ec.X0 + ec.X1) / 2, (ec.Y0 + ec.Y1) / 2
    render(acts, 'exploded.png', (cx + 3, cy + 6, 24), (0.42, 1.0, 0.9), 215, (0, 0, 1), angle=30, size=(1800, 1300))


def acrylic_shot():
    """亚克力面板单独一张：白底丝印 + 显示窗玻璃，斜着看得到 1mm 的厚度和圆角"""
    if not ec.ACRY_T:
        return
    cx, cy = (ec.X0 + ec.X1) / 2, (ec.Y0 + ec.Y1) / 2
    render(acrylic_actors(), os.path.join('..', 'acrylic', 'acrylic.png'), (cx, cy, 0.55), (0.38, 0.60, 0.70), 152, (0, 1, 0), angle=22, size=(1500, 900), head=True, ssao=False)


def main():
    acts = scene()
    cx = (ec.X0 + ec.X1) / 2
    cy, cz = (ec.Y0 + ec.Y1) / 2, ec.Z_TOP / 2
    sw = ec.PART['SW5'] if KEY3 else ec.PART['SW1']     # 三按键版看中间的菜单键
    # 正面：拿在手里的样子（按键边在上），舒展 3/4 视角展示正面新版界面与顶部三键
    render(acts, 'front.png', (cx + 0.5, cy + 0.5, cz), (0.28, 0.56, -1.0), 124, (0, 1, 0), angle=24)
    # 背面：绕竖轴翻过来，按键边还在上；后盖、喇叭孔、四颗螺丝
    render(acts, 'back.png', (cx, cy, cz), (0.32, 0.6, 1.0), 120, (0, 1, 0))
    # 开关特写：从上往下看按键那条长边，稍微偏前；屏在画面下方（字是正的），后盖在上方
    close = 'lever' if not KEY3 else 'keys'
    render(acts, f'{close}.png', (sw['x'] - 3.0, ec.Y1 - 5.0, 2.0), (0.22, 1.0, -0.62), 84, (0, 0, 1), angle=26)
    # 拼一张：正面大图在上，背面、开关特写在下面各占一半
    f, b, l = (Image.open(os.path.join(OUT, f'{n}.png')) for n in ('front', 'back', close))
    half = (W // 2, H // 2)
    sheet = Image.new('RGB', (W, H + half[1]), (255, 255, 255))
    sheet.paste(f, (0, 0))
    sheet.paste(b.resize(half, Image.LANCZOS), (0, H))
    sheet.paste(l.resize(half, Image.LANCZOS), (half[0], H))
    path = os.path.join(OUT, 'overview.png')
    sheet.save(path)
    print('输出', os.path.relpath(path, ROOT))
    exploded()
    if not KEY3:                         # 亚克力两种外壳通用，只在拨杆版那趟出一张
        acrylic_shot()


if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    main()
