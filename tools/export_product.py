"""导出装配好的整机 STL（前壳 + 后盖 + 按钮 + 屏 + PCB + 电池 + 喇叭），给 sketch-to-3d 画草图视频用。
用法：python tools/export_product.py <输出.stl> [--jog]
相机默认看 +z；整机正面朝 +z 时用 `--az 218` 能看到亚克力面和显示窗。
"""
import os, sys

sys.stdout.reconfigure(encoding='utf-8')
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import enclosure_cad as ec
import cadquery as cq


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    if not args:
        print('用法：python tools/export_product.py <输出.stl> [--jog]')
        return 1
    out = args[0]
    f, c = ec.front(), ec.cover()
    btns = ec.buttons()
    d = ec.dummies()
    parts = [f.val(), c.val()] + [b.val() for b in btns]
    for k in ('屏', 'PCB', '电池', '喇叭'):
        if k in d:
            parts.append(d[k].val())
    if ec.JOG:                                  # 拨杆版还要戴上帽子和滑盖
        parts.append(ec.jog_cap().val())
        parts.append(ec.jog_shutter(0.0).val())
    whole = cq.Compound.makeCompound(parts)
    bb = whole.BoundingBox()
    whole = whole.translate(cq.Vector(-bb.center.x, -bb.center.y, -bb.zmin))
    cq.exporters.export(cq.Workplane('XY').add(whole), out, tolerance=0.02, angularTolerance=0.15)
    b = whole.BoundingBox()
    print(f'整机 {b.xlen:.2f} × {b.ylen:.2f} × {b.zlen:.2f}mm，{len(parts)} 个零件 → {out}')
    return 0


if __name__ == '__main__':
    sys.exit(main())
