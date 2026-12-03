# 单词机外壳 3D 模型：前壳 + 后盖 + 三个按钮，导出 STEP（能在别的 CAD 里改）和 STL（直接切片）
# 用法：python tools/enclosure_cad.py           三按键版（要 cadquery：pip install cadquery）
#       python tools/enclosure_cad.py --jog     拨杆版（TM-2023 侧拨开关代替三个侧按键），输出到自己的文件夹
# 输出（两个版本各住一个文件夹，文件名不再带 _screw / _jog_screw 后缀）：
#   cad/enclosure-3key/  front.step/.stl、cover.step/.stl、buttons.stl、plate.stl（几件摆在一块板上）、
#                        assembly.step（含假的屏、PCB、器件）、preview-*.svg
#   cad/enclosure-jog/   同上，另有 cap.step/.stl（拨杆帽子）、shutter.step/.stl（滑动盖板），没有 buttons.stl
# 文档图：docs/enclosure/3key/enclosure-3d.svg（+ .json）、docs/enclosure/jog/enclosure-3d.svg（+ .json）
# 器件位置读 data/eda/placement.json（嘉立创 EDA 导出，tools/eda_import.py 生成），改了板子重跑一次就行
#
# 坐标：x 沿长度、y 沿宽度，原点在 PCB 左下角，和布局图一样（看元件面）；z 是厚度方向，0 = 面框外表面，往后盖方向为正
# 方案见 README 第 7 节"外壳"、docs/enclosure/<版本>/enclosure-3d.svg：
#   - 滑入式：屏 + PCB 先靠右放，再往左推 0.9，USB 座伸进左端壁上的闭合口
#   - 后盖：垂直放下（定位柱才能直着插进 PCB 的孔），4 颗 M2 沉头螺丝拧进左端实心端块和右端凸台
#     两根定位柱插进 PCB 左端的两个孔，把板子定住、压向屏；右端两块挡块顶住 PCB 右边沿，插 USB 的力经挡块压到右端墙
#   - 侧按键：三个单独打印的按钮，从里面塞进按键那面墙的孔（11-19 起翘板键废弃）
#   - 材料：前壳、后盖都用 PETG（定位柱、螺丝牙要韧，PLA 脆）
# 打 ★ 的参数等实物量了再改
import json, math, os, sys
import cadquery as cq

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
# 拨杆版（--jog，11-24）：三个侧按键换成一个 XKB TM-2023 侧拨开关 SW1（布局图右上角，拿在手里在上边靠左；拨杆伸出顶边），读 placement_jog.json。
#   没有按钮。按键墙在开关那一段从 PCB 上表面到墙顶整个挖穿：屏 + PCB 带着开关从后面放进来、再往左推 1.2，开关本体伸出板边约 2.4，
#   要从这个口里过；后盖长出一块舌片把开关上面和右边空着的地方补上，外面看到的是开关的扇形前沿和伸出来的拨杆
JOG = '--jog' in sys.argv
VER = 'jog' if JOG else '3key'                  # 版本名 = 输出文件夹名（cad/enclosure-<VER>/、docs/enclosure/<VER>/）
OUT = os.path.join(ROOT, 'cad', 'enclosure-' + VER)
DOC = os.path.join(ROOT, 'docs', 'enclosure', VER)
E = json.load(open(os.path.join(ROOT, 'data', 'eda', 'placement_jog.json' if JOG else 'placement.json'), encoding='utf-8'))
PART = {p['ref']: p for p in E['parts']}
PAD = {q['ref']: q for q in E['pads']}
PCB_W, PCB_H, PCB_T = E['board']['w'], E['board']['h'], 1.2       # 板厚（11-27 改 1.2，原来 1.0）

# ── 尺寸参数（mm）──
SCR_W, SCR_H, SCR_T = 56.2, 27.07, 0.8          # 屏模组
WALL, GAP, FRAME, COVER = 1.2, 0.2, 1.9, 1.5     # 壁厚、屏到内壁的间隙、面框、后盖
# 面框 1.2 → 1.6（11-26）：正面贴 1mm 亚克力、挖 1.05 沉台（板厚 + 0.05 胶层），窗口那圈只剩 0.55；
#   1.2 的话只剩 0.15，一层都不到。代价是整机厚 0.4（12.11 → 12.51）
# 11-27：胶从 0.05 手工 UV 胶改成 0.15 双面胶（3M 9495LE 或同类），厂家按 TAPE_CUTOUT 模切贴好；
#   不削窗口那圈（保持 0.55），而是面框再加 0.1 → 1.7，整机厚 12.51 → 12.61，前壳要重打验证。
ACRY_T, ACRY_GAP, ACRY_INSET = 1.0, 0.15, 1.0    # 亚克力板厚、双面胶厚、沉台离外形内缩（让开 0.5 的前沿倒角）
# 侧按键：三个单独按钮（11-19 起翘板键废弃）。推杆已经伸进墙里约 0.5，按键那面墙加厚到 2.2 才放得下"凸缘 + 行程"。
#   墙外皮 BTN_SKIN 开孔，按钮头 BTN_CAP（x × z）从孔里伸出去、凸出外壳 BTN_PROUD；凸缘 BTN_FL 比孔大一圈，卡在墙内侧挖的窝里，
#   凸缘背面离推杆 KEY_PRELOAD_GAP。按钮从里面塞进孔，装好屏和 PCB 后推杆挡着，掉不出来。孔、窝都比按钮大 BTN_CLR（单边）
BTN_SKIN, BTN_CAP, BTN_FL, BTN_PROUD, BTN_CLR, BTN_R = 0.8, (7.0, 4.0), (8.5, 5.4), 1.2, 0.15, 0.8
# 11-19：按钮凸出 0.6 → 1.2（好摸），头上倒角跟着从 0.25 加到 0.4
# 按钮尺寸上限（11-18 算过）：头 10.5 × 4.8 / 凸缘 12.0 × 6.2（窝之间留 1.2 隔筋）。
# 取 7 × 4：键间留约 6.5 好盲按，按边角不易歪，外皮孔上沿桥接短
WALL_KEY = 2.2        # 按键那面墙：三按键版要放"凸缘 + 行程"，拨杆版固定住开关不让它凸出太多
# 后盖固定（11-19）：屏几乎和内腔一样大，螺丝柱放在腔里会挡住屏 + PCB 放进去，所以两端各加长 END_EXT 做成实心端块，螺丝打在端块四角，
#   宽度、厚度不变。后盖变成盖住整个外形的平板（前壳的墙只到后盖内表面），沉头螺丝从后盖拧进端块里的底孔。
#   M2 自攻进 PETG：底孔 ø1.8（打出来约 ø1.65）、深 SCREW_DEPTH；后盖过孔 ø2.3，外面 90° 沉头孔 ø4.0（M2 沉头头径 3.8，装好低于表面约 0.1）。
#   螺丝：左端 M2 × 6 沉头（平头）自攻（后盖 1.5 + 进端块 4.5），右端 M2 × 5（见 RSCREW）；机牙沉头螺丝直接拧也行（PETG 能自己攻出牙）
#   左端变厚后 USB 插头够不到座子：USB 口外面挖沉台 USB_POCKET（宽 × 高，圆角），沉台底就是原来的墙外表面（插口离它 0.14）
SCREW_PILOT, SCREW_DEPTH, SCREW_CLR, SCREW_CSK = 1.8, 7.5, 2.3, 4.0   # 底孔画 ø1.8：FDM 小孔打出来小 0.1～0.2，实际约 ø1.65，正好给 M2 自攻（11-19 review）
# 端块按最小需要算（11-19：原来螺丝放端块正中、两边各留 1.85，端块 5.4，太长）：底孔边离内腔 SCREW_IN（3 圈线），
#   螺丝中心离端面 / 长边外表面 SCREW_OUT（沉头孔半径 2.0 + 外沿倒角 0.3 外再留约 0.15 平面）→ 端块 1.2 + 0.85 + 2.45 = 4.5，每端加长 3.3
# 11-19 第三版：底孔离内腔 1.2 → 1.6（自攻会把孔往外撑，孔四周至少留 1.6 ≈ 4 圈线）；左端螺丝改 M2 × 6，进端块 4.5（≈ 2 倍直径）
SCREW_IN, SCREW_OUT = 1.6, 2.6        # 11-19 review：2.45 时沉头孔边离外沿倒角只剩 0.15，打出来连成一片，加到 2.6
END_EXT = round(SCREW_IN + SCREW_PILOT / 2 + SCREW_OUT - WALL, 2)
# 11-26：左端两颗竖螺丝原来也放在离长边 2.6 的地方，正好压在圆角上——螺丝中心到圆角圆心（R_OUT = 1.7）只有 √(0.9² + 0.9²) = 1.27，
#   Ø2.3 过孔有 0.72、Ø4.0 沉头锥有 1.57 落到圆角外面（渲染图角上是锯齿缺口，自攻拧进去会把角撑裂）。
#   x 动不了（底孔离内腔已是 1.6 的下限），只能往 y 里挪。要过孔完全在材料里：离圆心 ≥ R_OUT + 1.15 = 2.85；
#   要沉头锥落在平面上：≥ R_OUT + 2.0 = 3.7 → √(0.9² + dy²) ≥ 3.7 → dy ≥ 3.6 → 离长边 ≥ 5.3。
#   上限是充电灯的导光孔：LED1 在 y = 21.54，上面那颗螺丝不能挤过去（导光孔 Ø1.8 + 螺丝孔 Ø1.8，两个孔边至少留 0.4）。
#   取 5.6：上面那颗 y = 23.84，离导光孔 0.50；下面那颗 y = 4.17，离 USB 沉台下沿 1.85；锥边离圆角 0.30
SCREW_Y = 5.6
# 11-19 第二版：只有左端加长、两颗竖螺丝；右端不加长，两颗螺丝从右端面横着拧进后盖上的凸台（右端挡块往上加粗）。
#   右端不能用"舌头插槽"：挡块伸到 PCB 上表面以下 0.85、离 PCB 边只有 0.15，后盖最后 0.85 只能垂直放下，横着一动就撞 PCB
#   RSCREW：(螺丝 y, 凸台 y 范围, 凸台左端 x)。凸台 5 宽、底孔四周留 1.65；x 从 54.0 起避开喇叭（x ≤ 53.8）；
#   下面那个 y ≥ 3.75 避开天线 U5（y ≤ 3.63），上面那个 y ≤ 21.9 避开喇叭焊盘 SPK+（y 22.33 起，焊线从这里往上走）
#   螺丝：左端 M2 × 6 沉头自攻（竖着进端块 4.5），右端 M2 × 5 沉头自攻（穿过端墙 1.2 + 间隙 0.1，进凸台 3.7；凸台只有 4.2 长，放不下 M2 × 6）
RSCREW = [(6.25, (3.75, 8.75), 54.0), (19.4, (16.9, 21.9), 54.0)]
RSCREW_BELOW = 1.65                              # 底孔下面留的厚度
RSCREW_DROP = 2.6                                # 横螺丝中心在后盖内表面以下多少（沉头孔 ø4.0 上沿离墙顶外倒角还有 0.3）
USB_POCKET = (12.0, 6.4) if JOG else (13.0, 7.4)  # 三键版恢复原尺寸，给插头外壳多留一点间隙
USB_POCKET_R = 2.5
COVER_LIP = (0.8, 1.0)                           # 后盖底面沿两条长墙内侧往下伸的边（厚、高），让后盖边和前壳对齐
# 右端 FPC 翻折占的长度、滑入式装配的余量。屏 + PCB 靠右 SLIDE + GAP 放下去时，USB 座前沿（伸出板边 1.36）要离左端墙内侧 ≥ 0.1，
# 所以 SLIDE ≥ 1.36 − 0.3 + 0.1 − 0.2 ≈ 0.96（原来 0.7 不够，往下放时座子会刮墙）
FOLD, SLIDE = 1.0, 1.0
TAPE = 1.15                                      # 屏和 PCB 之间（泡棉双面胶，FPC2 座子高 1.0 夹在这层）
# 电池下面最高的器件（Flash W25Q128JVSIQ，SOP-8 208mil，约 2.16）、间隙、电池厚。换 WSON-8（0.75）能薄 0.51，但烙铁焊不了，11-19 定用 SOP-8
PARTS_H, BATT_GAP, BATT_T = 2.16, 0.5, 4.0     # 11-30 间隙 0.3 → 0.5，软包电池怕压元件
R_OUT = 1.7                                      # 外壳竖棱圆角；内腔圆角 = R_OUT − WALL = 0.5（屏是直角，左端离内壁只有 0.2，圆角不能大于约 0.6）
# 分体线（11-26）：离正面 1.2 的一条凹槽绕外壳一圈，深 0.35、高 0.6
#   按键墙 2.2、其他墙 1.2，不做处理的话顶边在正面看比左右下宽一倍；这条线让四面统一读成"1.2 面框 + 一整块"
SEAM_Z, SEAM_D = (1.2, 1.8), 0.35
# 显示窗（规格书）：显示区 48.5 × 23.67，离非 FPC 端（左端）1.7、离两条长边 1.7；开窗每边比显示区大 0.2，外沿 45° 倒角
DISP_W, DISP_H, DISP_EDGE, WIN_MARGIN, WIN_CHAMFER = 48.5, 23.67, 1.7, 0.2, 0.6
# 11-26（实装）：左边（USB 端）面框只有 6.8、右边 9.2，屏幕装进去时窗口左边能看到 LCD 边上一线黑白。
#   窗口左边往回收 WIN_GROW_L = 1.0（面框加宽 1），右边不动；亚克力丝印窗同步收，保持 0.2 白边。
WIN_GROW_L = 1.0
# USB 口：9.3 × 3.6 跑道形，外沿倒角 0.3；USB 座高 3.2，口中心在 PCB 上表面以上 1.6
USB_W, USB_D, USB_CH = 9.3, 3.6, 0.3
LED_THIN = 0.42                                  # 充电灯：内侧挖到只剩这么厚（白色 / 本色 PLA、PETG 透光）；None = 开 ø1.0 通孔

# 后盖固定（11-19 定，11-26 唯一方案）：4 颗 M2 沉头螺丝。屏几乎和内腔一样大，前壳内侧任何往腔里伸的东西（螺丝柱、托条）
#   都会挡住屏 + PCB 放进去，所以螺丝不放在腔里，改成两端加长成实心端块（左端）和右端凸台，见下面 SCREW_* / RSCREW
# 定位柱（后盖上）：孔 ø2.2 → 柱尖 ø1.9、长 0.7（板厚 1.0，不穿出去）；柱身 ø3.0 压在孔边，根部 ø3.6 加强
PIN_TIP, PIN_TIP_L, PIN_BODY, PIN_ROOT = None, 0.7, 3.0, 3.6
KEY_ZC = 0.85                                    # 推杆中心离 PCB 上表面的高度（EVQPUC02K 高 1.65）★
KEY_TIP_Y = 27.72                                # 推杆最外沿的 y（EDA 外框伸出板边 0.72，偏保守）★ 实物量了改
KEY_PRELOAD_GAP = 0.20                           # 按钮凸缘离推杆留的间隙（避免首层象脚/贴片公差把开关压死）
BTN_BAR = (3.4, 1.0, 0.35)                       # 中键顶面盲按定位棱：长(x) × 底宽(z) × 凸高(y)
# RESET / BOOT 不开针孔（11-17 定：要按就拆后盖）；轻触开关高度只用在碰撞检查 ★
SW_TACT_H = 2.0
# 喇叭出声孔（11-26 四版）：不要沉台了，就在 1.5 厚的后盖平板上开 4 条长圆孔。
#   三版是"外表面挖 10.4 × 14.6 × 0.3 浅沉台 + 4 条孔"，实打发现缝外面糊成一圈毛边：后盖外表面朝下打，
#   那个沉台翻过来就是朝下的 0.3 深洞，盖在洞上的 1.2 面板成了悬空首层（还被 4 条孔切成 2.0 宽的外框和 1.4 宽的筋），
#   PETG 的料在半空卷起来被喷头拖着走。沉台只影响外观，去掉以后首层是完整一块。
#   缝高同时从 1.6 收到 1.4（实物看着太宽）：孔 6.4 × 1.4（两头半圆 R0.7），4 条间距 3.0，整体 6.4 × 10.4，
#   出声面积 4 × 8.54 ≈ 34mm²（原来 5 个圆孔 22.6mm²），落在 9 × 16 的喇叭里。★ 拿到喇叭规格书再对出声口位置
SPK_GRILLE = {'slot': (6.4, 1.4), 'pitch': 3.0, 'n': 4}
# 喇叭 9 × 16 × 4.5（粘在后盖内侧）、电池 402530：四角 / 两端的定位挡块高 0.8
SPK = (44.8, 8.0, 53.8, 24.0)
BATT = (7.5, 1.0, 37.5, 26.0)
STOP_H = 0.8
# 右端挡块（后盖上）：从后盖伸到 PCB 那一层，填 PCB 右边沿和右端墙之间的空当（离 PCB 0.15）。插 USB 时 PCB 往右顶，
# 力经挡块压到右端墙（受压），不靠两根定位柱受弯。y 范围避开 PCB 圆角（2mm）和 FPC 翻折区（7.3～19.8）。
# （11-17 去掉了挡块往下伸到面框的脚：离面框只留 0.1，打印误差一叠加就先顶住面框，后盖合不到位；右端现在靠脚尖压在 PCB 上撑着）
# 只有最底下那一截受压（PCB 边沿 → 挡块 → 右端墙），上面只是挂在后盖上，所以做成薄片：y 方向 RSTOP_W，竖边圆角，根部 1mm 斜坡放宽到 RSTOP_ROOT
# 每块挡块再往里伸一个脚尖（RSTOP_TOE × 0.8 高），搭在 PCB 上表面右边沿，从上面把 PCB 右端压向屏（PCB 右边没有定位孔，11-17 加）。
# 上面那块在 y 20～22：再往上会压到喇叭焊盘 SPK+（y 22.3 起），再往下进 FPC 翻折区（y 19.8 以下）
RSTOP_GAP, RSTOP_YC, RSTOP_W, RSTOP_ROOT, RSTOP_Z, RSTOP_TOE = 0.15, (4.75, 21.0), 2.0, 3.0, None, 0.8   # RSTOP_Z：挡块底面，None = PCB 贴屏面以上 0.15
# 侧按键竖槽：推杆伸出板边 0.72，比侧壁内侧还靠外，屏 + PCB 往下放时会刮墙。所以按键窝上面开一条竖槽一直到墙顶（深到舌片内表面），
# 宽度 = 推杆宽 2.5 + 往右靠 0.9 的余量 + 两边 0.3；后盖边上对应长出三个小舌头把槽口填上，外面看不到缝
KEY_ACT_W = 2.5
# 拨杆版：TM-2023 高 1.65；拨杆（规格书侧视图）宽 2.8、伸出扇形前沿 1.5、离开关底面 0.4、厚 1.2 ★ 实物量了改。
# 开关外框取 EDA 的 PDF（含拨杆），扇形前沿 = 外框外沿 − 1.5。挖口两边、舌片离开关顶面各留 JOG_CLR
JOG_H, JOG_LEVER, JOG_CLR = 1.65, (2.8, 1.5, 0.4, 1.2), 0.3
# 外形（规格书）：方形底座宽 9.5，上面是扇形（张角 110°），拨杆从扇形正中伸出；扇形圆心就是转轴 ★
# 11-25：零件表里只有一个尼龙件（① Keystake 拨柄），拨杆和扇形塑料条是一体的，拨的时候整个扇形一起转 ±JOG_TURN。
#   宽度按 EDA 丝印取 10.3（规格书写 9.8，取大的），厚度按整个开关高算，扫过的范围偏保守 ★ 实物确认
JOG_BASE_W, JOG_FAN, JOG_TURN = 9.5, (55, 10.3), 20    # 底座宽；(扇形半张角, 两端宽)；最大摆角
# 拨杆帽子（11-26）：独立打印件，开口朝里从外面套到拨杆上、点胶固定，以后拨帽子不直接摸细拨杆。
#   外形由"可打印壁厚"倒推：内腔 = 拨杆 + 单边 JOG_CAP_FIT，外面再加两倍 JOG_CAP_T。
#   套到底正好顶在扇形前沿（y = 拨杆尖 − 伸出量）上，自带限位。跟着拨杆一起转，挖口要让它不碰壳。
JOG_CAP_T, JOG_CAP_FIT, JOG_CAP_END, JOG_CAP_CLR = 0.45, 0.03, 31.75, 0.15
# 滑盖（11-26）：一块盖住整个开关槽的滑车，两侧墙坐在外壳面上，跟着帽子左右滑。
#   帽子在 JOG_PIN_Z 以上收成 ØJOG_PIN_D 的圆柱，从滑车顶板的孔穿上来 —— 圆柱在圆孔里自转，不会被 ±20° 别住。
#   帽子顶上再加一个 ØJOG_BRIM 的帽檐压在顶板上，防止滑车从帽子上脱开。
JOG_SH_W, JOG_SH_Z, JOG_SH_WALL = 17.5, (2.20, 8.00), 0.8     # 滑车宽、两侧墙 z 范围（要包住 Ø4.8 销孔，孔边留 0.5）
JOG_SH_PLATE, JOG_SH_TOP = 0.45, 31.20                        # 顶板厚、滑车上表面
JOG_PIN_Z, JOG_PIN_D, JOG_PIN_H = 30.75, 4.0, 1.10            # 圆柱起点、直径、高度
JOG_BRIM_D, JOG_BRIM_T = 5.6, 0.35                            # 帽檐直径、厚（要比销孔大，压住滑车）
JOG_SH_HOLE = 4.8                                             # 滑车顶板的销孔：要能过帽子的方截面（对角线 4.34），又要被帽檐压住
# 挡肩：挖口左右外表面各一条竖凸棱，单手握持时手掌、手指不容易碰到拨杆。(宽, 比拨杆尖矮多少, 底端起点 z)，例如 (2.0, 0.3, 0.8)。
# 挡肩内侧离拨杆尖摆到底的位置要 ≥ 0.5（摆动范围按扇形圆心算，见 jog_switch）
# 11-25 试过一版，太丑去掉了（None = 不要），误触靠固件处理
JOG_GUARD = None

# ── 由上面推出来的 ──
sx, sy = (SCR_W - PCB_W) / 2, (SCR_H - PCB_H) / 2
Z_SCR = FRAME                       # 屏前表面
Z_TAPE = Z_SCR + SCR_T              # 屏背面
Z_PCB = Z_TAPE + TAPE               # PCB 贴屏面
Z_PCBTOP = Z_PCB + PCB_T            # PCB 元件面
Z_BATT0 = Z_PCBTOP + PARTS_H + BATT_GAP
Z_BATT1 = Z_BATT0 + BATT_T          # 后盖内表面
Z_TOP = Z_BATT1 + COVER             # 后盖外表面 = 整机厚度
RSCREW_Z = Z_BATT1 - RSCREW_DROP    # 右端横螺丝的中心高度
XW0, XW1 = -(sx + GAP + WALL), PCB_W + sx + FOLD + SLIDE + GAP + WALL   # 两端墙外表面
EXT = END_EXT                                    # 左端加长成实心端块，右端不加长
X0, X1 = XW0 - EXT, XW1
Y0 = -(sy + GAP + WALL)
Y1 = PCB_H + sy + GAP + WALL_KEY                 # 按键那面墙加厚，外表面往外挪
IX0, IX1, IY0, IY1 = XW0 + WALL, XW1 - WALL, Y0 + WALL, Y1 - WALL_KEY
Z_SHELL = Z_BATT1                   # 前壳墙顶：后盖盖在墙顶上
R_IN = R_OUT - WALL
# 螺丝位置：端块正中、离长边外表面和端面一样远
SCREWS = [(X0 + SCREW_OUT, y) for y in (Y0 + SCREW_Y, Y1 - SCREW_Y)]
PIN_TIP = PIN_TIP or E['holes'][0]['d'] - 0.3

usb, led = PART['USB0'], PART['LED1']
KEYS = [] if JOG else [('SW4', 'dot'), ('SW5', 'bar'), ('SW2', 'dot')]   # 布局坐标从左到右：下、菜单、上（拿在手里左右反过来）；拨杆版没有按钮
notes = []

def box(x0, y0, z0, x1, y1, z1):
    return cq.Workplane('XY').box(x1 - x0, y1 - y0, z1 - z0, centered=False).translate((x0, y0, z0))

def rbox(x0, y0, x1, y1, z0, z1, r):
    w = cq.Workplane('XY').box(x1 - x0, y1 - y0, z1 - z0, centered=False).translate((x0, y0, z0))
    return w.edges('|Z').fillet(r) if r > 0 else w

def cyl(x, y, z0, z1, d):
    return cq.Workplane('XY').circle(d / 2).extrude(z1 - z0).translate((x, y, z0))

def cone(x, y, z0, z1, d0, d1):
    return cq.Workplane('XY').add(cq.Solid.makeCone(d0 / 2, d1 / 2, z1 - z0, cq.Vector(x, y, z0)))

def prism_x(x0, x1, pts):
    """在 YZ 平面画多边形（点是 (y, z)），沿 x 从 x0 拉到 x1"""
    pl = cq.Plane(origin=(x0, 0, 0), xDir=(0, 1, 0), normal=(1, 0, 0))
    return cq.Workplane(pl).polyline(pts).close().extrude(x1 - x0)

def prism_y(y0, y1, pts):
    """在 XZ 平面画多边形（点是 (x, z)），沿 y 从 y0 拉到 y1"""
    pl = cq.Plane(origin=(0, y1, 0), xDir=(1, 0, 0), normal=(0, -1, 0))
    return cq.Workplane(pl).polyline(pts).close().extrude(y1 - y0)

# ───────── 前壳 ─────────
def front():
    outer = rbox(X0, Y0, X1, Y1, 0, Z_SHELL, R_OUT)
    outer = outer.faces('<Z').edges().chamfer(0.5).faces('>Z').edges().chamfer(0.3)   # 正面边用 45° 倒角（圆角贴着打印板那一圈会悬空）
    # 分体线：z = SEAM_Z 的一条槽绕外壳一圈（深 SEAM_D）。按键墙 2.2 比别的墙厚 1，正面看顶边那条"眉"比左右下宽一倍；
    #   切成这条线以后，四面都读成"1.2 的面框 + 后面一整块"，顶边那块就变成了按键轨，不再像多出来的一条边。
    #   只切顶面会在两个圆角处断头，所以整圈切；槽在 z 1.2～1.8，碰不到按键窝（z 3 起）、USB 沉台和导光孔
    d = 0.5
    seam = (rbox(X0 - d, Y0 - d, X1 + d, Y1 + d, SEAM_Z[0], SEAM_Z[1], R_OUT + d)
            .cut(rbox(X0 + SEAM_D, Y0 + SEAM_D, X1 - SEAM_D, Y1 - SEAM_D, SEAM_Z[0] - 1, SEAM_Z[1] + 1, R_OUT - SEAM_D)))
    s = outer.cut(seam)
    # 亚克力沉台：整面内缩 ACRY_INSET 挖 ACRY_T + ACRY_GAP 深，板嵌进去和外形侧面平齐（板另切，不在这里出 STL）
    if ACRY_T:
        s = s.cut(rbox(X0 + ACRY_INSET, Y0 + ACRY_INSET, X1 - ACRY_INSET, Y1 - ACRY_INSET, -0.2, ACRY_T + ACRY_GAP, R_OUT - ACRY_INSET))
        notes.append(f'亚克力沉台 {X1 - X0 - 2 * ACRY_INSET:.1f} × {Y1 - Y0 - 2 * ACRY_INSET:.2f} × 深 {ACRY_T + ACRY_GAP:.2f}（板 {ACRY_T} + 胶 {ACRY_GAP}），圆角 {R_OUT - ACRY_INSET:.1f}；窗口那圈剩 {FRAME - ACRY_T - ACRY_GAP:.2f}')
    s = s.cut(rbox(IX0, IY0, IX1, IY1, FRAME, Z_TOP + 1, R_IN))

    # 显示窗：显示区 + 每边 0.2，外沿 45° 倒角；左边面框再收 WIN_GROW_L（实装时盖住屏幕边上的黑白）
    ww, wh = DISP_W + 2 * WIN_MARGIN - WIN_GROW_L, DISP_H + 2 * WIN_MARGIN
    cx = -sx + DISP_EDGE + DISP_W / 2 + WIN_GROW_L / 2     # 显示区靠左端（非 FPC 端）；左边面框加宽 → 窗口中心右移半格
    cy = PCB_H / 2
    c = WIN_CHAMFER + 0.2
    win = (cq.Workplane('XY').workplane(offset=-0.2).center(cx, cy).rect(ww + 2 * c, wh + 2 * c)
           .workplane(offset=c).rect(ww, wh).loft())
    s = s.cut(win).cut(box(cx - ww / 2, cy - wh / 2, -0.1, cx + ww / 2, cy + wh / 2, FRAME + 0.1))
    notes.append(f'显示窗 {ww:.2f} × {wh:.2f}，中心 x {cx:.2f}；左右面框 {cx - ww / 2 - X0:.2f} / {X1 - cx - ww / 2:.2f}'
                 f'（左边按实装多收了 {WIN_GROW_L:.2f}，不然屏幕边上会露出一线黑白）')

    # USB 口：跑道形，外沿倒角（先在端块上挖沉台，沉台底 = 原来的墙外表面）
    zc = Z_PCBTOP + 1.6
    if EXT:
        pw, ph = USB_POCKET
        pocket = (cq.Workplane('YZ').workplane(offset=X0 - 0.1).center(usb['y'], zc).rect(pw, ph).extrude(XW0 - X0 + 0.1)
                  .edges('|X').fillet(USB_POCKET_R))
        s = s.cut(pocket)
        if zc - ph / 2 < 0.8 or zc + ph / 2 > Z_SHELL - 0.8:
            raise SystemExit(f'USB 沉台 z {zc - ph / 2:.2f}～{zc + ph / 2:.2f} 太靠近面框或墙顶')
        notes.append(f'USB 沉台 {pw} × {ph}（圆角 {USB_POCKET_R}），深 {EXT}，沉台底离插口 {sx + GAP + WALL + usb["box"][0]:.2f}')
    pl = cq.Plane(origin=(XW0 - 0.2, usb['y'], zc), xDir=(0, 1, 0), normal=(1, 0, 0))
    e = USB_CH + 0.2
    s = s.cut(cq.Workplane(pl).slot2D(USB_W + 2 * e, USB_D + 2 * e).workplane(offset=e).slot2D(USB_W, USB_D).loft())
    s = s.cut(cq.Workplane(pl).slot2D(USB_W, USB_D).extrude(WALL + 0.6))
    front_out = -usb['box'][0]
    notes.append(f'USB 口中心 y {usb["y"]:.2f}、z {zc:.2f}；座子前沿伸出板边 {front_out:.2f}，插口离外表面 {sx + GAP + WALL - front_out:.2f}（≤ 0.45 才插得到底）')

    # 充电灯：端壁内侧挖薄（或开通孔）；左端块厚，挖一个 ø1.8 深孔到离外表面 LED_THIN
    #   （11-26：原来 Ø2，和上面那颗螺丝孔只差 0.004 就贴上了；LED 本体 1.27 × 2.1、发光点更小，Ø1.8 够）
    lz = Z_PCBTOP + 0.4
    if LED_THIN:
        s = s.cut(cq.Workplane('XY').add(cq.Solid.makeCylinder(0.9, IX0 - X0 - LED_THIN + 0.1, cq.Vector(IX0 + 0.1, led['y'], lz), cq.Vector(-1, 0, 0))))
    else:
        s = s.cut(cq.Workplane('XY').add(cq.Solid.makeCylinder(0.5, IX0 - X0 + 0.4, cq.Vector(IX0 + 0.2, led['y'], lz), cq.Vector(-1, 0, 0))))

    # 螺丝底孔：从墙顶往下 SCREW_DEPTH，口上 0.3 倒角好对准
    for x, y in SCREWS:
        s = s.cut(cyl(x, y, Z_SHELL - SCREW_DEPTH, Z_SHELL + 0.1, SCREW_PILOT)).cut(cone(x, y, Z_SHELL - 0.3, Z_SHELL + 0.01, SCREW_PILOT, SCREW_PILOT + 0.6))
    x, y = SCREWS[0]
    notes.append(f'左端：加长 {EXT}（实心端块 {EXT + WALL:.1f} 厚），2 颗 M2 × 6 沉头自攻竖着拧，底孔 ø{SCREW_PILOT} 深 {SCREW_DEPTH}，螺丝离端面 {x - X0:.2f}、离长边 {y - Y0:.2f}；'
                 f'底孔离内腔 {IX0 - x - SCREW_PILOT / 2:.2f}、离外表面 {x - X0 - SCREW_PILOT / 2:.2f}')
    # 右端墙：两个横着的过孔，外面 90° 沉头
    for y, _, _ in RSCREW:
        s = s.cut(cq.Workplane('XY').add(cq.Solid.makeCylinder(SCREW_CLR / 2, WALL + 0.4, cq.Vector(IX1 - 0.2, y, RSCREW_Z), cq.Vector(1, 0, 0))))
        h = (SCREW_CSK - SCREW_CLR) / 2
        s = s.cut(cq.Workplane('XY').add(cq.Solid.makeCone(SCREW_CLR / 2, SCREW_CSK / 2 + 0.01, h + 0.01, cq.Vector(XW1 - h, y, RSCREW_Z), cq.Vector(1, 0, 0))))
    notes.append(f'右端：不加长，2 颗 M2 × 5 沉头自攻从端面横着拧进后盖凸台，y = ' + '、'.join(str(y) for y, _, _ in RSCREW) + f'，z = {RSCREW_Z:.2f}')
    return jog_keys(s) if JOG else button_keys(s)

def button_keys(s):
    """按钮版的墙：外皮开孔（按钮头伸出去），内侧挖窝（放凸缘，顶面 45° 不悬空），窝上面开竖槽让推杆下去"""
    skin_in = Y1 - BTN_SKIN                         # 外皮内表面
    fl_in = KEY_TIP_Y + KEY_PRELOAD_GAP             # 凸缘贴推杆那面
    if skin_in - fl_in < 0.7:
        raise SystemExit(f'墙太薄：凸缘只剩 {skin_in - fl_in:.2f}mm 厚，把 WALL_KEY 加大')
    for ref, _ in KEYS:
        kx, kz = PART[ref]['x'], Z_PCBTOP + KEY_ZC
        hw, hh = BTN_CAP[0] + 2 * BTN_CLR, BTN_CAP[1] + 2 * BTN_CLR
        hole = (cq.Workplane('XY').box(hw, Y1 + 0.2 - (skin_in - 0.05), hh, centered=(True, False, True))
                .edges('|Y').fillet(BTN_R + BTN_CLR).translate((kx, skin_in - 0.05, kz)))
        s = s.cut(hole)
        pw, ph = BTN_FL[0] + 2 * BTN_CLR, BTN_FL[1] + 2 * BTN_CLR
        zb, zt = kz - ph / 2, kz + ph / 2
        s = s.cut(prism_x(kx - pw / 2, kx + pw / 2, [(IY1 - 0.1, zb), (skin_in, zb), (skin_in, zt), (IY1 - 0.1, zt + (skin_in - IY1 + 0.1))]))
        ca, cb = kx - KEY_ACT_W / 2 - 0.3, kx + KEY_ACT_W / 2 + SLIDE + GAP + 0.3
        s = s.cut(box(ca, IY1 - 0.1, zt - 0.01, cb, key_channel_face(), Z_TOP + 0.1))
    notes.append(f'单独按钮：墙厚 {WALL_KEY}，外皮 {BTN_SKIN}，按钮头 {BTN_CAP[0]} × {BTN_CAP[1]} 凸出 {BTN_PROUD}，凸缘 {BTN_FL[0]} × {BTN_FL[1]} × {skin_in - fl_in:.2f}，'
                 f'离推杆 {KEY_PRELOAD_GAP}；按键力就是开关的 2.2N；三个键 x = ' + '、'.join(f'{PART[r]["x"]:.2f}' for r, _ in KEYS))
    return s

def jog_span():
    """拨杆版按键墙挖口的 x 范围：装好时开关外框左沿，到靠右放下时（+ SLIDE + GAP）的右沿，两边各留 JOG_CLR"""
    b = PART['SW1']['box']
    return b[0] - JOG_CLR, b[2] + SLIDE + GAP + JOG_CLR

JOG_SLOT_IN = 0.1        # 舌片比挖口再收进去多少（单边）
JOG_SEAM = 0.25          # 舌片外表面比外壳凹进去多少，做接缝的阴影线

def jog_slot(R=None, z0=None, z1=None, ymax=None):
    """拨杆版挖口的实体：扇形绕圆心转 ±JOG_TURN 扫过、再按装配平移 SLIDE + GAP 复制一份，
    各向外留 R 得到的**胶囊形**截面，从 PCB 上表面以下 0.1 拉到墙顶以上。
    墙厚方向按扇形收口：墙内表面宽、外表面窄，外面看不见机内。
    R 默认 = 扇形半径 + JOG_CLR；ymax 给定时外面只到 ymax（舌片往外收一点做阴影线）"""
    p, b = PART['SW1'], PART['SW1']['box']
    _, r, yc, _ = jog_fan()
    R = r + JOG_CLR if R is None else R
    dx, xc = SLIDE + GAP, p['x']
    z0 = Z_PCBTOP - 0.1 if z0 is None else z0
    z1 = Z_SHELL + 0.1 if z1 is None else z1
    ymax = Y1 + 0.1 if ymax is None else ymax
    c = R - r                                    # 余量：扇形、拨杆、帽子都往外让这么多
    lw, lo = JOG_LEVER[0], JOG_LEVER[1]
    # 矩形（相对转轴，带平移位置）：拨杆要同时让开装好位置和装配时右移 SLIDE + GAP 的位置；
    # 帽子是装好以后才从外面套上去的，只按装好位置算
    cw, _, _, _, cy0, cy1 = jog_cap_size()
    rects = [(lw / 2 + c, (b[3] - lo - 0.6 - yc) - c, (b[3] - yc) + c, (0.0, dx)),
             (cw / 2 + c, cy0 - yc - c, cy1 - yc + c, (0.0,))]
    s = (cyl(xc, yc, z0, z1, 2 * R)
         .union(cyl(xc + dx, yc, z0, z1, 2 * R))
         .union(box(xc, yc - R, z0, xc + dx, yc + R, z1)))
    # 拨杆摆 ±JOG_TURN 扫过的地方也要让开（扇形在墙顶附近已经收窄，光按扇形算会切到拨杆外角）；
    # 装好位置和装配时右移 SLIDE + GAP 的位置都要让
    for hw, ry0, ry1, shifts in rects:
        for shift in shifts:
            for t in range(-JOG_TURN, JOG_TURN + 1, 5):
                q = box(xc + shift - hw, yc + ry0, z0, xc + shift + hw, yc + ry1, z1)
                s = s.union(q.rotate((xc + shift, yc, z0), (xc + shift, yc, z1), t))
    return s.intersect(box(xc - R - 1, IY1 - 0.1, z0, xc + dx + R + 1, ymax, z1))

def jog_keys(s):
    """拨杆版的按键墙：开关那一段从 PCB 上表面以下 0.1 到墙顶开一条胶囊形的槽，
    槽是跟着扇形收口的（内宽外窄），后盖舌片把开关上面那一段补上"""
    b = PART['SW1']['box']
    xa, xb = jog_span()
    if xb > IX1 - 1.0:
        raise SystemExit(f'开关挖口右沿 x {xb:.2f} 离右端墙内侧只剩 {IX1 - xb:.2f}')
    slot = jog_slot()
    s = s.cut(slot)
    arc, r, yc, _ = jog_fan()
    def slot_w(y):
        bb = slot.intersect(box(X0 - 5, y - 0.02, Z_PCBTOP, X1 + 5, y + 0.02, Z_PCBTOP + 0.5)).val().BoundingBox()
        return bb.xlen
    notes.append(f'拨杆版：按键墙 z {Z_PCBTOP - 0.1:.2f} 以上开槽（跟着扇形和帽子收口），跨 x {xa:.2f}～{xb:.2f} 的矩形范围；'
                 f'墙内表面处宽 {slot_w(IY1):.2f}、外表面处宽 {slot_w(Y1):.2f}；'
                 f'离右端墙内侧 {IX1 - xb:.2f}、离外壳右上圆角起点 {XW1 - R_OUT - xb:.2f}')
    notes.append(f'开关扇形前沿 y {arc:.2f}，外壳外表面 y {Y1:.2f}（{"冒出" if arc > Y1 else "缩进"} {abs(arc - Y1):.2f}）；拨杆尖 y {b[3]:.2f}，伸出外壳 {b[3] - Y1:.2f}')
    sx_ = PART['SW1']['x']
    _, _, yc, _ = jog_fan()
    swing = (b[3] - yc) * math.sin(math.radians(JOG_TURN)) + JOG_LEVER[0] / 2 * math.cos(math.radians(JOG_TURN))
    reach = (sx_ - swing, sx_ + swing)                                         # 拨杆尖左右摆到底的范围
    if reach[0] < xa or reach[1] > xb:
        raise SystemExit(f'拨杆尖摆到 x {reach[0]:.2f}～{reach[1]:.2f}，出了挖口')
    notes.append(f'拨杆尖摆动范围 x {reach[0]:.2f}～{reach[1]:.2f}（转轴到尖 {b[3] - yc:.2f}，±{JOG_TURN}°），离挖口两边 {reach[0] - xa:.2f} / {xb - reach[1]:.2f}')
    if not JOG_GUARD:
        return s
    # 挡肩：贴着挖口两边（隔 0.2），伸出外表面 = 拨杆伸出 − JOG_GUARD[1]；底端 45° 斜坡（面框朝下打印不悬空），顶到墙顶以下 0.6；外侧竖棱圆角
    gw, below, gz0 = JOG_GUARD
    gh = b[3] - Y1 - below
    zt = Z_SHELL - 0.6
    spans = ((xa - 0.2 - gw, xa - 0.2), (xb + 0.2, xb + 0.2 + gw))
    if spans[1][1] > XW1 - R_OUT - 0.1:
        raise SystemExit(f'右挡肩到 x {spans[1][1]:.2f}，压到外壳右上圆角（{XW1 - R_OUT:.2f} 起）')
    if spans[0][1] > reach[0] - 0.5 or spans[1][0] < reach[1] + 0.5:
        raise SystemExit(f'挡肩挡住拨杆：拨杆尖摆到 x {reach[0]:.2f}～{reach[1]:.2f}')
    for x0, x1 in spans:
        g = prism_x(x0, x1, [(Y1 - 0.01, gz0), (Y1 + gh, gz0 + gh), (Y1 + gh, zt), (Y1 - 0.01, zt)])
        s = s.union(g.edges('|Z and >Y').fillet(0.4))
    notes.append(f'挡肩：x {spans[0][0]:.2f}～{spans[0][1]:.2f}、{spans[1][0]:.2f}～{spans[1][1]:.2f}（各宽 {gw}），伸出外表面 {gh:.2f}（比拨杆尖矮 {below}），'
                 f'z {gz0:.1f}～{zt:.2f}；两条之间空 {spans[1][0] - spans[0][1]:.2f}，拨杆尖摆动范围 x {reach[0]:.2f}～{reach[1]:.2f}，离挡肩 {reach[0] - spans[0][1]:.2f} / {spans[1][0] - reach[1]:.2f}')
    return s

def jog_fan():
    """扇形外壳：(扇形前沿 y, 半径, 圆心 y, 两端 y)。半径由两端宽和张角算，前沿 = 外框外沿 − 拨杆伸出"""
    b = PART['SW1']['box']
    half, span = JOG_FAN
    arc = b[3] - JOG_LEVER[1]
    r = span / 2 / math.sin(math.radians(half))
    yc = arc - r
    return arc, r, yc, yc + r * math.cos(math.radians(half))

def jog_cap_size():
    """帽子外形：(宽 x, 高 z, z 下, z 上, y 起, y 止)"""
    p, b = PART['SW1'], PART['SW1']['box']
    lw, lo, lz, lt = JOG_LEVER
    w = lw + 2 * JOG_CAP_FIT + 2 * JOG_CAP_T
    h = lt + 2 * JOG_CAP_FIT + 2 * JOG_CAP_T
    zc = Z_PCBTOP + lz + lt / 2
    return w, h, zc - h / 2, zc + h / 2, (b[3] - lo) + 0.03, JOG_CAP_END

def ycyl(x, z, y0, y1, d):
    """沿 +y 的圆柱（帽子/滑车的轴线是 y）"""
    return cq.Workplane('XY').add(cq.Solid.makeCylinder(d / 2, y1 - y0, cq.Vector(x, y0, z), cq.Vector(0, 1, 0)))

def jog_cap():
    """拨杆帽子：套在拨杆上的独立件（开口朝里 −y，从外面推进去，套到底顶在扇形前沿）"""
    p = PART['SW1']
    lw, lo, lz, lt = JOG_LEVER
    w, h, cz0, cz1, y0, y1 = jog_cap_size()
    xc, zc = p['x'], (cz0 + cz1) / 2
    body = box(xc - w / 2, y0, cz0, xc + w / 2, JOG_PIN_Z, cz1).edges('|Y').fillet(0.3)
    pin = ycyl(xc, zc, JOG_PIN_Z, JOG_PIN_Z + JOG_PIN_H, JOG_PIN_D)
    brim = ycyl(xc, zc, JOG_PIN_Z + JOG_PIN_H, JOG_PIN_Z + JOG_PIN_H + JOG_BRIM_T, JOG_BRIM_D)
    outer = body.union(pin).union(brim)
    cav = box(xc - lw / 2 - JOG_CAP_FIT, y0 - 0.1, cz0 + JOG_CAP_T,
              xc + lw / 2 + JOG_CAP_FIT, JOG_PIN_Z + JOG_PIN_H - 0.40, cz1 - JOG_CAP_T)
    cap = outer.cut(cav)
    # 内腔口 0.35 导向倒角：往里推的时候不用对得太准
    mouth = cq.selectors.BoxSelector((xc - 10, y0 - 0.02, cz0 - 2), (xc + 10, y0 + 0.02, cz1 + 2))
    return cap.edges(mouth).chamfer(0.35)

def jog_shutter_travel():
    """滑车的行程：销的中心跟着拨杆绕转轴走，半径 = 销的中点离转轴"""
    _, _, yc, _ = jog_fan()
    return ((JOG_PIN_Z + JOG_PIN_H / 2) - yc) * math.sin(math.radians(JOG_TURN))

def jog_shutter(dx=0.0):
    """滑动盖板：罩住整个开关槽的滑车，两侧墙坐在外壳面上，跟着帽子左右滑 dx"""
    p = PART['SW1']
    xc = p['x']
    x0, x1 = xc - JOG_SH_W / 2 + dx, xc + JOG_SH_W / 2 + dx
    z0, z1 = JOG_SH_Z
    y0 = Y1 + 0.02
    body = box(x0, y0, z0, x1, JOG_SH_TOP, z1)
    # 内腔从底面掏到顶板；x 方向掏穿 —— 两端墙会滑到外壳的槽上面，必须去掉
    cav = box(x0 - 1, y0 - 0.1, z0 + JOG_SH_WALL, x1 + 1, JOG_SH_TOP - JOG_SH_PLATE, z1 - JOG_SH_WALL)
    sh = body.cut(cav)
    hole = ycyl(xc + dx, (z0 + z1) / 2, Y1, JOG_SH_TOP + 0.1, JOG_SH_HOLE)
    return sh.cut(hole)

def jog_switch(dx=0.0, turn=0.0):
    """TM-2023（装好时的位置，x 方向可平移 dx）。返回 (底座, 拨柄)：底座是方的、焊在板上不动；
    拨柄 = 扇形塑料条 + 拨杆（一体），绕扇形圆心转 turn 度"""
    p, b = PART['SW1'], PART['SW1']['box']
    lw, lo, lz, lt = JOG_LEVER
    arc, r, yc, ye = jog_fan()
    xc, z0 = p['x'] + dx, Z_PCBTOP
    a = math.radians(JOG_FAN[0])
    base = box(xc - JOG_BASE_W / 2, b[1] + 0.5, z0, xc + JOG_BASE_W / 2, yc, z0 + JOG_H)
    fan = (cq.Workplane('XY').workplane(offset=z0).moveTo(xc, yc).lineTo(xc - r * math.sin(a), ye)
           .threePointArc((xc, arc), (xc + r * math.sin(a), ye)).close().extrude(JOG_H))
    lever = box(xc - lw / 2, arc - 0.6, z0 + lz, xc + lw / 2, b[3], z0 + lz + lt).edges('>Y').fillet(0.35)
    key = fan.union(lever).union(jog_cap())     # 帽子跟着拨杆一起转，碰撞检查按整包算
    if turn:
        key = key.rotate((xc, yc, 0), (xc, yc, 1), turn)
    return base, key

def jog_sweep(dx=0.0):
    """拨柄从左拨到底到右拨到底扫过的范围（每 5° 一个位置合在一起；扇形两边每步重叠，不会漏）"""
    out = None
    for t in range(-JOG_TURN, JOG_TURN + 1, 5):
        k = jog_switch(dx, t)[1]
        out = k if out is None else out.union(k)
    return out

def jog_tongue():
    """拨杆版后盖舌片：只补挖口在开关上面的那一段（截面是同一个胶囊，比挖口再收 JOG_SLOT_IN）。
    外表面比外壳凹 JOG_SEAM —— 接缝处留一条阴影线，看着像是故意做的凹口，两块板没对齐也不显眼"""
    _, r, yc, _ = jog_fan()
    zt = max(Z_PCBTOP + JOG_H + JOG_CLR, jog_cap_size()[3] + JOG_CAP_CLR)   # 要躲开帽子顶面
    Rin = r + JOG_CLR - JOG_SLOT_IN
    t = jog_slot(Rin, zt, Z_BATT1 + 0.01, Y1 - JOG_SEAM)
    w = lambda y: 2 * math.sqrt(max(0.0, Rin * Rin - (y - yc) ** 2)) + SLIDE + GAP
    notes.append(f'后盖舌片：胶囊形，内外表面宽 {w(IY1):.2f} / {w(Y1 - JOG_SEAM):.2f}（比挖口单边收 {JOG_SLOT_IN}），'
                 f'z {zt:.2f}～{Z_BATT1:.2f}（离开关顶面 {zt - Z_PCBTOP - JOG_H:.2f}、离帽顶 {zt - jog_cap_size()[3]:.2f}）；'
                 f'外表面 y {Y1 - JOG_SEAM:.2f}，比外壳凹 {JOG_SEAM}（阴影线）')
    return t

def buttons():
    """三个按钮（装好时的位置）：凸缘（背面 0.2 倒角消首层象脚）+ 按钮头 + 中键顶面盲按定位棱"""
    skin_in, fl_in = Y1 - BTN_SKIN, KEY_TIP_Y + KEY_PRELOAD_GAP
    out = []
    for ref, mark in KEYS:
        kx, kz = PART[ref]['x'], Z_PCBTOP + KEY_ZC
        fl = (cq.Workplane('XY').box(BTN_FL[0], skin_in - fl_in, BTN_FL[1], centered=(True, False, True))
              .edges('|Y').fillet(0.6).faces('<Y').edges().chamfer(0.2).translate((kx, fl_in, kz)))
        cap = (cq.Workplane('XY').box(BTN_CAP[0], Y1 + BTN_PROUD - skin_in + 0.01, BTN_CAP[1], centered=(True, False, True))
               .edges('|Y').fillet(BTN_R).faces(">Y").edges().chamfer(0.4).translate((kx, skin_in - 0.01, kz)))
        btn = fl.union(cap)
        if mark == 'bar':
            # 中键顶面横向定位棱（打印时顶面朝上，45° 梯形截面免支撑，盲按一摸即识）
            bl, bw, bh = BTN_BAR
            y_top = Y1 + BTN_PROUD
            ridge = (cq.Workplane('XZ').workplane(offset=-(y_top - 0.02))
                     .center(kx, kz).rect(bl, bw)
                     .workplane(offset=-(bh + 0.02)).rect(bl - 2 * bh, bw - 2 * bh).loft())
            btn = btn.union(ridge)
        out.append(btn)
    return out

# ───────── 后盖 ─────────
def cover():
    """后盖：盖住整个外形的平板（坐在前壳墙顶上），四角沉头过孔；底面沿两条长墙内侧伸一圈边对齐；还有一个右端凸台接横螺丝"""
    c = rbox(X0, Y0, X1, Y1, Z_BATT1, Z_TOP, R_OUT)
    c = c.faces('>Z').edges().chamfer(0.3).faces('<Z').edges().chamfer(0.3)       # 和前壳墙顶的倒角合成一条 V 形分型线，错位看不出来
    t, h = COVER_LIP
    for ya, yb in ((IY0 + 0.1, IY0 + 0.1 + t), (IY1 - 0.1 - t, IY1 - 0.1)):
        c = c.union(box(IX0 + 2.0, ya, Z_BATT1 - h, IX1 - 2.0, yb, Z_BATT1 + 0.01))
    c = cover_inside(c)
    if JOG:
        c = c.union(jog_tongue())
    else:
        c = c.union(button_tongues())
    for x, y in SCREWS:
        c = c.cut(cyl(x, y, Z_BATT1 - 0.1, Z_TOP + 0.1, SCREW_CLR))
        c = c.cut(cone(x, y, Z_TOP - (SCREW_CSK - SCREW_CLR) / 2, Z_TOP + 0.01, SCREW_CLR, SCREW_CSK + 0.02))
    # 右端凸台：从后盖内表面伸到横螺丝下面 1.85，贴着右端墙（离墙 0.1，和挡块齐平）；里面横着的底孔，口上倒角
    xr = IX1 - 0.1
    deps = []
    for y, (ya, yb), xa in RSCREW:
        if yb > PAD['SPK+']['y'] - PAD['SPK+']['h'] / 2 - 0.4 and xa < PAD['SPK+']['x'] + PAD['SPK+']['w'] / 2 + 0.4 and ya < PAD['SPK+']['y']:
            raise SystemExit(f'右端凸台 y {ya}～{yb} 压到喇叭焊盘 SPK+')
        c = c.union(box(xa, ya, RSCREW_Z - SCREW_PILOT / 2 - RSCREW_BELOW, xr, yb, Z_BATT1 + 0.01))
        dep = xr - xa + 0.02                     # 底孔打穿凸台：螺丝长度公差 ±0.25，盲孔底只剩 0.3 时偏长的螺丝会顶裂凸台末端；左边离喇叭 0.2，螺丝尖出不去
        c = c.cut(cq.Workplane('XY').add(cq.Solid.makeCylinder(SCREW_PILOT / 2, dep + 0.01, cq.Vector(xr + 0.01, y, RSCREW_Z), cq.Vector(-1, 0, 0))))
        c = c.cut(cq.Workplane('XY').add(cq.Solid.makeCone(SCREW_PILOT / 2 + 0.3, SCREW_PILOT / 2, 0.3, cq.Vector(xr + 0.01, y, RSCREW_Z), cq.Vector(-1, 0, 0))))
        deps.append(dep)
    notes.append(f'后盖：{X1 - X0:.1f} × {Y1 - Y0:.2f} 平板，左端 2 个过孔 ø{SCREW_CLR} + 90° 沉头孔 ø{SCREW_CSK}；长墙内侧对齐边 {t} × {h}；'
                 f'右端 2 个凸台（5 宽，底孔四周 ≥ 1.65），横底孔 ø{SCREW_PILOT} 深 ' + '、'.join(f'{d:.1f}' for d in deps))
    return c

def button_tongues():
    """三键版后盖限位舌片：垂直插进前壳按键墙的三条竖槽，封住槽口并抑制按钮 Z 向窜动。
    内侧与后盖长边对齐边相连增强根部，底面停在按键窝顶面以上 0.15（不碰推杆与按钮凸缘）。"""
    t_lip, _ = COVER_LIP
    ya = IY1 - 0.1 - t_lip                     # 与对齐边内侧对齐，根部连成一体
    yb = key_channel_face() - 0.15             # 离竖槽底留 0.15 间隙
    kz = Z_PCBTOP + KEY_ZC
    zt = kz + (BTN_FL[1] + 2 * BTN_CLR) / 2    # 按钮窝直段顶面
    z0 = zt + 0.15                             # 离凸缘顶面 0.30，留出按压与打印公差
    res = None
    for ref, _ in KEYS:
        kx = PART[ref]['x']
        ca = kx - KEY_ACT_W / 2 - 0.3 + 0.15
        cb = kx + KEY_ACT_W / 2 + SLIDE + GAP + 0.3 - 0.15
        tg = box(ca, ya, z0, cb, yb, Z_BATT1 + 0.01)
        # 下端朝外沿 0.3 倒角，合盖插入竖槽时自动导向不刮边
        tg = tg.cut(prism_x(ca - 0.1, cb + 0.1, [(yb - 0.3, z0 - 0.01), (yb + 0.01, z0 - 0.01), (yb + 0.01, z0 + 0.3)]))
        res = tg if res is None else res.union(tg)
    notes.append(f'按钮限位舌片：3 条插进按键竖槽，y {ya:.2f}～{yb:.2f}、z {z0:.2f}～{Z_BATT1:.2f}（单边间隙 0.15）')
    return res

def cover_inside(c):
    """后盖内侧两种版本都有的：定位柱、喇叭孔和挡块、右端挡块、电池挡块"""
    # 定位柱：根部 ø3.6 → 柱身 ø3.0 一直到 PCB 上表面，柱尖 ø1.9 插进孔、头上倒角
    for h in E['holes']:
        x, y = h['x'], h['y']
        c = c.union(cone(x, y, Z_BATT1 - 0.6, Z_BATT1 + 0.01, PIN_BODY, PIN_ROOT))
        c = c.union(cyl(x, y, Z_PCBTOP, Z_BATT1 - 0.5, PIN_BODY))
        c = c.union(cyl(x, y, Z_PCBTOP - PIN_TIP_L + 0.25, Z_PCBTOP + 0.01, PIN_TIP))
        c = c.union(cone(x, y, Z_PCBTOP - PIN_TIP_L, Z_PCBTOP - PIN_TIP_L + 0.25, PIN_TIP - 0.5, PIN_TIP))
    # 喇叭：外表面不挖沉台（四版，朝下打印时那块面板会变成悬空首层、打糊），直接在 1.5 厚的平板上开 4 条长圆孔
    sxc, syc = (SPK[0] + SPK[2]) / 2, (SPK[1] + SPK[3]) / 2
    g = SPK_GRILLE
    sw, sh = g['slot']
    for i in range(g['n']):
        dy = syc + (i - (g['n'] - 1) / 2) * g['pitch']
        c = c.cut(cq.Workplane('XY').workplane(offset=Z_BATT1 - 0.1).center(sxc, dy).slot2D(sw, sh).extrude(Z_TOP - Z_BATT1 + 0.3))
    notes.append(f'喇叭孔：{g["n"]} 条 {sw} × {sh} 长圆孔（间距 {g["pitch"]}），出声面积约 '
                 f'{g["n"] * ((sw - sh) * sh + math.pi * (sh / 2) ** 2):.0f}mm²，平板上直接开、不做沉台')
    # 喇叭闭合围堰：替代四角 L 挡块，一圈连续 0.8 厚 × 0.8 高围框把喇叭前脸封在出声孔上，减少前后声短路
    g, th = 0.15, 0.8
    ring = (box(SPK[0] - g - th, SPK[1] - g - th, Z_BATT1 - STOP_H, SPK[2] + g + th, SPK[3] + g + th, Z_BATT1 + 0.01)
            .cut(box(SPK[0] - g, SPK[1] - g, Z_BATT1 - STOP_H - 0.1, SPK[2] + g, SPK[3] + g, Z_BATT1 + 0.1)))
    c = c.union(ring)
    notes.append(f'喇叭闭合围堰：内腔 {SPK[2] - SPK[0] + 2 * g:.1f} × {SPK[3] - SPK[1] + 2 * g:.1f}，壁厚 {th}、高 {STOP_H}（防前后声短路）')
    # 右端挡块：x 从 PCB 右边沿 + 0.15 到后盖边，z 从后盖内表面伸到 PCB 贴屏面以上 0.15；朝 PCB 那条底边倒角 0.4，合盖时不刮 PCB
    zb = RSTOP_Z or Z_PCB + 0.15
    xa, xb = PCB_W + RSTOP_GAP, IX1 - 0.1
    xa_boss = min(r[2] for r in RSCREW)        # 螺丝凸台左端（54.0），补强块要从这儿连着凸台
    for yc in RSTOP_YC:
        ya, yb = yc - RSTOP_W / 2, yc + RSTOP_W / 2
        fin = rbox(xa, ya, xb, yb, zb, Z_BATT1 + 0.01, 0.4)
        fin = fin.union(box(PCB_W - RSTOP_TOE, ya, Z_PCBTOP, xa + 0.2, yb, Z_PCBTOP + 0.8))   # 脚尖：压住 PCB 上表面右边沿
        toe_x = PCB_W - RSTOP_TOE                  # 脚尖上面（打印时是下面）补一个 45° 斜撑，不悬空
        fin = fin.union(prism_y(ya, yb, [(toe_x, Z_PCBTOP + 0.79), (xa + 0.2, Z_PCBTOP + 0.79), (xa + 0.2, Z_PCBTOP + 0.8 + (xa + 0.2 - toe_x))]))
        # 11-26（打印）：挡块比螺丝凸台低 2.16，打印时是整块后盖上两个 2×2 的孤岛（一层才 4mm²、1～2 秒就打完），
        #   PETG 顶上被喷头拖成毛团（实打照片：两根柱子下半截好看，顶上全是钩子）。把凸台在挡块这段往下延，
        #   离 PCB 上表面留 0.2，孤岛从 2.16 高降到 0.85 高；挡块和 PCB 边的接触面、凸台强度都不动。
        fin = fin.union(box(xa_boss, ya, Z_PCBTOP + 0.2, xb, yb, Z_BATT1 + 0.01))
        root = (cq.Workplane('XY').workplane(offset=Z_BATT1 - 1.0).center((xa + xb) / 2, yc).rect(xb - xa, RSTOP_W)
                .workplane(offset=1.01).rect(xb - xa, RSTOP_ROOT).loft())
        fin = fin.union(root).cut(prism_y(ya - 0.1, yb + 0.1, [(xa - 0.01, zb - 0.01), (xa + 0.4, zb - 0.01), (xa - 0.01, zb + 0.4)]))
        c = c.union(fin)
    notes.append(f'右端挡块（薄片）{xb - xa:.2f} × {RSTOP_W}，x {xa:.2f}～{xb:.2f}（离 PCB {RSTOP_GAP}），z {zb:.2f}～{Z_BATT1:.2f}，y 中心 ' + '、'.join(str(y) for y in RSTOP_YC)
                 + f'；脚尖伸进 PCB 上表面 {RSTOP_TOE}，压住右端；挡块这一段凸台往下延到 z {Z_PCBTOP + 0.2:.2f}（离 PCB 0.2），打印孤岛只剩 0.85 高')
    # 电池：两端各两块挡块（长边离托条太近，不放）
    for x in (BATT[0] - 0.2 - 0.6, BATT[2] + 0.2):
        for ya, yb in ((BATT[1] + 2, BATT[1] + 7), (BATT[3] - 7, BATT[3] - 2)):
            c = c.union(box(x, ya, Z_BATT1 - STOP_H, x + 0.6, yb, Z_BATT1 + 0.01))
    # 加强筋（11-26）：后盖 1.5 厚、螺丝只在两端。中间大部分被电池（x 7.5～37.5）和喇叭（44.8～53.8）顶着，
    #   只有电池右沿到喇叭左沿这 7.3mm 是悬空的——在这条缝里加一条竖筋（沿 y 贯通）撑住；左边那 10mm 有两根定位柱顶着，不用加
    c = c.union(rbox(41.0 - 0.8, IY0 + 0.1, 41.0 + 0.8, IY1 - 0.1, Z_BATT1 - 0.8, Z_BATT1 + 0.01, 0.3))
    return c

# ───────── 装配检查：假的屏、PCB、器件放进去，看和外壳有没有撞 ─────────
HEIGHT = {'USB0': 3.2, 'U4': 2.16, 'SW2': 1.65, 'SW4': 1.65, 'SW5': 1.65, 'SW1': 1.65, 'BOOT': SW_TACT_H, 'RESET': SW_TACT_H, 'D1': 1.45, 'U2': 1.45,
          'U1': 0.75, 'U3': 0.9, 'U5': 1.1, 'U6': 1.1, 'X1': 0.9, 'LED1': 1.1}

def key_channel_face():
    """侧按键竖槽的槽底 y：推杆外沿 + 0.1，但不能比舌片内表面还深"""
    return min(KEY_TIP_Y + 0.1, Y1 - 0.5)              # 推杆外沿 + 0.1，外面至少留 0.5

def acrylic(z=0.0):
    """亚克力面板（外面激光切，不出 STL）：外形 = 沉台 − 0.1 单边、1.0 厚、圆角 = 沉台圆角 − 0.1。
    背面丝印白底，除透明窗（47.5 × 23.67，左边比显示区多盖 WIN_GROW_L）全部印白 —— 返回 (整块板, 丝印层)：
    整块板给半透明玻璃材质；丝印层是里侧 0.1 厚的一层，挖掉透明窗，比外壳窗口留 0.2 白边，不透明白色"""
    if not ACRY_T:
        return None, None
    a = ACRY_INSET + 0.15                    # 比沉台每边小 0.15：激光切 ±0.1 的公差也塞得进
    z0, z1 = z, ACRY_T + z            # 板正面和外壳正面平齐，双面胶在板后面（ACRY_GAP）
    cx = -sx + DISP_EDGE + DISP_W / 2 + WIN_GROW_L / 2       # 跟外壳窗口同心（左边面框加宽 1mm）
    cy = PCB_H / 2
    ww = DISP_W - WIN_GROW_L
    plate = rbox(X0 + a, Y0 + a, X1 - a, Y1 - a, z0, z1, R_OUT - a)
    win = rbox(cx - ww / 2, cy - DISP_H / 2, cx + ww / 2, cy + DISP_H / 2, z0 - 0.1, z1 + 0.1, 0.6)
    return plate.cut(win), rbox(cx - ww / 2, cy - DISP_H / 2, cx + ww / 2, cy + DISP_H / 2, z0, z1, 0.6)


def part_h(p):
    """器件高度（mm，从 PCB 上表面算）：表里有的按表，没有的 0402 按 0.5、二极管 / MOS 按 1.1、其余阻容 0.8"""
    return HEIGHT.get(p['ref'], 0.5 if 'C0402' in p['footprint'] or 'L0402' in p['footprint'] else 1.1 if p['ref'][0] in 'DQ' else 0.8)

def dummies(dx=0.0):
    out = {'屏': box(-sx + dx, -sy, Z_SCR, PCB_W + sx + dx, PCB_H + sy, Z_TAPE),
           'PCB': rbox(dx, 0, PCB_W + dx, PCB_H, Z_PCB, Z_PCBTOP, E['board']['r'])}
    for h in E['holes']:
        out['PCB'] = out['PCB'].cut(cyl(h['x'] + dx, h['y'], Z_PCB - 0.1, Z_PCBTOP + 0.1, h['d']))
    for p in E['parts']:
        b = p['box']
        if p['side'] == 'B':
            out[p['ref']] = box(b[0] + dx, b[1], Z_PCB - 1.0, b[2] + dx, b[3], Z_PCB)
            continue
        if p['ref'] == 'USB0':                      # 金属壳 8.94 × 3.2 跑道形（外框含两侧插件脚，比壳宽）
            pl = cq.Plane(origin=(b[0] + dx, p['y'], Z_PCBTOP + 1.6), xDir=(0, 1, 0), normal=(1, 0, 0))
            out['USB0'] = cq.Workplane(pl).slot2D(8.94, 3.2).extrude(b[2] - b[0])
            continue
        if JOG and p['ref'] == 'SW1':                # TM-2023：方形底座 + 扇形外壳 + 拨杆 ★
            out['SW1'] = jog_switch(dx)[0].union(jog_sweep(dx))   # 底座 + 拨柄转动扫过的范围（偏保守）
            continue
        if p['ref'] in ('SW2', 'SW4', 'SW5'):        # 本体 4.7 宽在板内；伸出板边的只有推杆（约 2.5 宽）★
            kz = Z_PCBTOP + KEY_ZC
            out[p['ref']] = box(p['x'] - 2.35 + dx, b[1], Z_PCBTOP, p['x'] + 2.35 + dx, PCB_H, Z_PCBTOP + 1.65).union(
                box(p['x'] - 1.25 + dx, PCB_H - 0.01, kz - 0.6, p['x'] + 1.25 + dx, KEY_TIP_Y, kz + 0.6))
            continue
        hgt = part_h(p)
        # 外框比本体大一圈（含焊盘、丝印）；侧按键外框往外伸的部分按推杆算，其余器件缩 0.2 当本体
        k = 0 if p['ref'] in ('SW2', 'SW4', 'SW5', 'SW1', 'USB0') else 0.2
        out[p['ref']] = box(b[0] + k + dx, b[1] + k, Z_PCBTOP, b[2] - k + dx, b[3] - k, Z_PCBTOP + hgt)
    if dx == 0:
        out['电池'] = box(BATT[0], BATT[1], Z_BATT0, BATT[2], BATT[3], Z_BATT1)
        out['喇叭'] = box(SPK[0], SPK[1], Z_BATT1 - 4.5, SPK[2], SPK[3], Z_BATT1)
    return out

def clash(a, items, skip=()):
    res = []
    for k, v in items.items():
        if k in skip:
            continue
        try:
            vol = a.intersect(v).val().Volume()
        except Exception:
            vol = 0
        if vol > 0.002:
            res.append(f'{k}（{vol:.3f}mm³）')
    return res

# ───────── 文档用的组合图（docs/enclosure/<版本>/enclosure-3d.svg）：6 个线框视图拼一张，README / 网页里用 ─────────
def _remap(shape, rows):
    """整体旋转（3 × 3 正交矩阵的三行 = 新的 x、y、z 轴在原坐标里的方向）；之后从 +z 正看：横轴 = 第 1 行，竖轴 = 第 2 行"""
    from OCP.gp import gp_Trsf
    from OCP.BRepBuilderAPI import BRepBuilderAPI_Transform
    shape = shape.val() if hasattr(shape, 'val') else shape
    tr = gp_Trsf()
    tr.SetValues(*rows[0], 0, *rows[1], 0, *rows[2], 0)
    return cq.Shape.cast(BRepBuilderAPI_Transform(shape.wrapped, tr, True).Shape())

def _camera(shape, toward, up=(0, 1, 0)):
    """斜看：toward = 从物体指向镜头的方向，up = 大致朝上的方向（默认 +y，按键那条长边朝上）"""
    n = lambda v: [c / math.sqrt(sum(x * x for x in v)) for c in v]
    cross = lambda a, b: [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
    z = n(toward)
    x = n(cross(up, z))
    y = cross(z, x)
    return _remap(shape, [x, y, z])

def _view(shape):
    """从 +z 正看的线框（只画看得见的线）→ (路径, 外包框)；坐标是 mm，y 朝上"""
    import re
    from cadquery.occ_impl.exporters.svg import getSVG
    shape = shape.val() if hasattr(shape, 'val') else shape
    s = getSVG(shape, {'width': 800, 'height': 800, 'projectionDir': (0, 0, 1), 'showAxes': False, 'showHidden': False})
    paths = re.findall(r'<path d="([^"]+)"', s[s.index('<!-- solid lines -->'):])
    nums = [float(v) for d in paths for v in re.findall(r'-?\d+\.?\d*(?:e-?\d+)?', d)]
    xs, ys = nums[0::2], nums[1::2]
    return paths, (min(xs), min(ys), max(xs), max(ys))

def _place(paths, bb, x, y, w, h, labels=(), pad=0.04, standalone=False):
    """把一个视图放进 (x, y, w, h) 的格子里：等比缩放、居中；labels = [(文字, 模型 x, 模型 y)]"""
    import html
    bw, bh = bb[2] - bb[0], bb[3] - bb[1]
    m = max(bw, bh) * pad
    vb = (bb[0] - m, -bb[3] - m, bw + 2 * m, bh + 2 * m)
    k = min(w / vb[2], h / vb[3])                      # px / mm，标注字号按它换算成 mm
    import re
    r2 = lambda d: re.sub(r'-?\d+\.\d+(?:e-?\d+)?', lambda mm: f'{float(mm.group()):.2f}', d)   # 坐标留 2 位小数，文件小一半多
    body = ''.join(f'<path d="{r2(d)}"/>' for d in paths)
    lab = ''.join(f'<text x="{lx:.2f}" y="{-ly:.2f}" font-size="{12 / k:.2f}" class="l">{html.escape(t)}</text>' for t, lx, ly in labels)
    head = (f'<svg xmlns="http://www.w3.org/2000/svg" class="cad" viewBox="{vb[0]:.2f} {vb[1]:.2f} {vb[2]:.2f} {vb[3]:.2f}">' if standalone
            else f'<svg x="{x}" y="{y}" width="{w}" height="{h}" viewBox="{vb[0]:.2f} {vb[1]:.2f} {vb[2]:.2f} {vb[3]:.2f}">')
    return head + f'<g transform="scale(1,-1)" class="ln">{body}</g>{lab}</svg>'

def doc_figure(shell, c, btns, d, path):
    import html
    comp = lambda objs: cq.Compound.makeCompound([o.val() if hasattr(o, 'val') else o for o in objs])
    front_all, whole = comp([shell] + btns), comp([shell, c] + btns)
    whole_scr = comp([shell, c, d['屏']] + btns)            # 整机正面带上屏，显示窗里不会透出后盖
    # 剖面：过中间按键（SW5；拨杆版过拨杆 SW1）切一片 0.05 厚，带上屏、PCB、开关、电池，从 +x 看（左 = 下边长墙，右 = 按键墙，下 = 面框）
    kref = 'SW1' if JOG else 'SW5'
    kx = PART[kref]['x']
    lever_out = PART['SW1']['box'][3] - Y1 if JOG else BTN_PROUD
    slab = box(kx - 0.025, Y0 - 1, -1, kx + 0.025, Y1 + 3, Z_TOP + 1)
    secs = []
    for o in [shell, c] + btns + [d[k] for k in ('屏', 'PCB', kref, '电池') if k in d]:
        try:
            v = o.intersect(slab).val()
            if v.Volume() > 1e-6:
                secs.append(v)
        except Exception:
            pass
    sec = _remap(cq.Compound.makeCompound(secs), [[0, 1, 0], [0, 0, 1], [1, 0, 0]])
    sec_labels = [('屏', PCB_H * 0.3, (Z_SCR + Z_TAPE) / 2 - 0.25), ('泡棉胶（空着画）', PCB_H * 0.3, (Z_TAPE + Z_PCB) / 2 - 0.25),
                  ('PCB', PCB_H * 0.3, (Z_PCB + Z_PCBTOP) / 2 - 0.25), ('电池', PCB_H * 0.3, (Z_BATT0 + Z_BATT1) / 2 - 0.25),
                  ('后盖', PCB_H * 0.3, Z_BATT1 + 0.45), ('面框', PCB_H * 0.03, 0.3),
                  ('开关', PCB_H - 3.6, Z_PCBTOP + 0.35)]
    sec_labels += ([('拨杆', Y1 - 0.6, Z_PCBTOP - 1.0), ('舌片', Y1 - 1.6, Z_BATT1 - 2.2)] if JOG
                   else [('按钮', Y1 - 1.2, Z_PCBTOP + KEY_ZC + BTN_CAP[1] / 2 + 1.0)])
    views = [
        (_camera(whole_scr, (-0.55, 0.75, -1.0)), '整机 · 正面斜看',
         ('显示窗、侧拨开关（拨杆伸出 %.1f）' % lever_out if JOG else '显示窗、三个按钮（凸出 %.1f）' % BTN_PROUD)
         + '；USB 沉台在右手边（布局坐标里的左端）', ()),
        (_camera(whole, (0.55, 0.75, 1.0)), '整机 · 背面斜看',
         '后盖、喇叭孔；左端 2 颗竖螺丝（图左）、右端 2 颗横螺丝（图右端面）', ()),
        (sec, '剖面 · 过拨杆' if JOG else '剖面 · 过中间按键', '从右端往左看；左边是下长墙，右边是按键那面墙' + ('（开关挖口，上面是后盖舌片）' if JOG else ''), sec_labels),
        (_camera(front_all, (-0.35, -0.8, 1.0)), '前壳里面',
         ('开关挖口' if JOG else '按钮窝和竖槽') + '、左端块螺丝孔、右端墙横孔、USB 口', ()),
        (_camera(c, (0.35, -0.8, -1.0)), '后盖里面',
         '定位柱、右端挡块和螺丝凸台、对齐边' + ('、开关舌片' if JOG else '') + '、喇叭和电池挡块', ()),
    ]
    endL = _remap(whole, [[0, -1, 0], [0, 0, 1], [-1, 0, 0]])     # 从左端外面看
    endR = _remap(whole, [[0, 1, 0], [0, 0, 1], [1, 0, 0]])       # 从右端外面看
    L = X1 - X0
    title = f'外壳{" · TM-2023 拨杆版" if JOG else ""} {L:.1f} × {Y1 - Y0:.2f} × {Z_TOP:.2f}mm（左端 M2 × 6 沉头自攻 2 颗，右端 M2 × 5 沉头自攻 2 颗）'
    sub = (f'tools/enclosure_cad.py --jog 生成 · 线框，单位 mm · 拨杆伸出外壳 {lever_out:.2f}（估），带拨杆宽 {Y1 - Y0 + lever_out:.2f}' if JOG
           else f'tools/enclosure_cad.py 生成 · 线框，单位 mm · 按钮凸出 {BTN_PROUD}，带按钮宽 {Y1 - Y0 + BTN_PROUD:.2f}')
    W, PW, PH, CAP, GAP_ = 1480, 480, 290, 28, 10
    out = [f'<text x="16" y="34" class="t">{html.escape(title)}</text>', f'<text x="16" y="56" class="s">{html.escape(sub)}</text>']
    top = 70
    cells = views + [(None, '两端', '左：USB 沉台（充电灯从里面挖薄，外面看不到）· 右：两个横螺丝的沉头孔', ())]
    jv = []                                              # 网页用：每个视图单独一张 SVG（docs/enclosure/<版本>/enclosure-3d.json）
    for i, (shape, name, cap, labels) in enumerate(cells):
        x0, y0 = GAP_ + (i % 3) * (PW + GAP_), top + (i // 3) * (PH + 2 * CAP + GAP_)
        out.append(f'<rect x="{x0}" y="{y0}" width="{PW}" height="{PH + 2 * CAP}" rx="6" class="bg"/>')
        out.append(f'<text x="{x0 + 12}" y="{y0 + 20}" class="h">{html.escape(name)}</text>')
        out.append(f'<text x="{x0 + 12}" y="{y0 + PH + CAP + 20}" class="s">{html.escape(cap)}</text>')
        if shape is not None:
            p, bb = _view(shape)
            out.append(_place(p, bb, x0 + 10, y0 + CAP, PW - 20, PH, labels))
            jv.append({'name': name, 'cap': cap, 'svg': _place(p, bb, 0, 0, 640, 400, labels, standalone=True)})
        else:
            ends = (('左端', '左端面：USB 沉台，USB 口在沉台底；充电灯从里面挖薄，外面看不到'),
                    ('右端', '右端面：两个横螺丝的沉头孔'))
            for k, (sh, lab) in enumerate(((endL, '左端'), (endR, '右端'))):
                p, bb = _view(sh)
                out.append(f'<text x="{x0 + PW // 4 + k * PW // 2}" y="{y0 + CAP + 40}" class="c">{lab}</text>')
                out.append(_place(p, bb, x0 + 10 + k * PW // 2, y0 + CAP + 50, PW // 2 - 20, PH - 60))
                jv.append({'name': ends[k][0], 'cap': ends[k][1], 'svg': _place(p, bb, 0, 0, 640, 260, standalone=True)})
    H = top + 2 * (PH + 2 * CAP + GAP_)
    style = ('<style>.t{font:600 20px sans-serif;fill:#1f2328}.s{font:13px sans-serif;fill:#59636e}.h{font:600 14px sans-serif;fill:#1f2328}'
             '.c{font:12px sans-serif;fill:#59636e;text-anchor:middle}.bg{fill:#f6f8fa;stroke:#d0d7de}'
             '.ln path{fill:none;stroke:#2b3038;stroke-width:1.1px;vector-effect:non-scaling-stroke;stroke-linecap:round;stroke-linejoin:round}'
             '.l{font-family:sans-serif;fill:#b03a2e;paint-order:stroke;stroke:#f6f8fa;stroke-width:0.25;font-weight:600}</style>')
    svg = (f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}">{style}'
           f'<rect width="{W}" height="{H}" fill="#fff"/>' + ''.join(out) + '</svg>')
    with open(path, 'w', encoding='utf-8') as fh:
        fh.write(svg)
    with open(path[:-4] + '.json', 'w', encoding='utf-8') as fh:
        json.dump({'title': title, 'sub': sub, 'size': [round(L, 2), round(Y1 - Y0, 2), round(Z_TOP, 2)], 'views': jv}, fh, ensure_ascii=False)
    return path

def main():
    os.makedirs(OUT, exist_ok=True)
    os.makedirs(DOC, exist_ok=True)
    f, c = front(), cover()
    btns = buttons()
    if JOG:
        b_ = PART['SW1']['box']
        cw, ch, _, cz1, cy0, cy1 = jog_cap_size()
        lw, lo, lz, lt = JOG_LEVER
        notes.append(f'拨杆帽子（独立件 cap.stl）：{cw:.2f}(x) × {ch:.2f}(z) × {cy1 - cy0:.2f}(y)，'
                     f'内腔 {lw + 2 * JOG_CAP_FIT:.2f} × {lt + 2 * JOG_CAP_FIT:.2f}、深 {cy1 - JOG_CAP_T - cy0:.2f}；'
                     f'套到底顶在扇形前沿 y {b_[3] - lo:.2f}；外端 y {cy1:.2f}（比拨杆尖多 {cy1 - b_[3]:.2f}），伸出外壳 {cy1 - Y1:.2f}')
        notes.append(f'滑盖（独立件 shutter.stl）：{JOG_SH_W:.2f}(x) × {JOG_SH_Z[1] - JOG_SH_Z[0]:.2f}(z) × {JOG_SH_TOP - Y1:.2f}(y)，'
                     f'行程 ±{jog_shutter_travel():.2f}（滑到两头时右端伸出外壳约 '
                     f'{max(0.0, PART["SW1"]["x"] + JOG_SH_W / 2 + jog_shutter_travel() - X1):.2f}）；'
                     f'顶板 Ø{JOG_SH_HOLE} 孔（能过帽子的方截面，对角 4.34），Ø{JOG_BRIM_D} 帽檐压在顶板上防脱')
    shell = f                                       # 只用来导出
    for b in btns:                                  # 碰撞检查时按钮算前壳的一部分（屏和 PCB 放进去之前就装好了）
        f = f.union(b)
    print(f'外壳 {X1 - X0:.2f} × {Y1 - Y0:.2f} × {Z_TOP:.2f}mm；前壳体积 {f.val().Volume() / 1000:.2f}cm³，后盖 {c.val().Volume() / 1000:.2f}cm³')
    for n in notes:
        print(' -', n)
    # 装好以后：前壳、后盖都不能碰到屏、PCB、器件、电池、喇叭；前壳和后盖之间也不能撞
    d = dummies()
    bad = {'前壳': clash(f, d), '后盖': clash(c, d, skip=('电池', '喇叭')), '前壳×后盖': clash(f, {'后盖': c})}
    # 装配过程：屏 + PCB 先靠右放 0.9（还没装后盖），往左推的路上不能碰前壳
    for dx in (SLIDE + GAP, (SLIDE + GAP) / 2):
        bad[f'PCB 靠右 {dx:.2f} 时×前壳'] = clash(f, dummies(dx))
    # 装屏 + PCB：靠右 0.9 垂直往下放进前壳，路上不能碰前壳（推杆走竖槽）
    drop = []
    for dz in (0.3, 1.0, 2.0, 3.0, 4.5, 6.0, 8.0, 10.0, 12.5):
        drop += [f'还差 {dz} 时{v}' for v in clash(f, {k: v.translate((0, 0, dz)) for k, v in dummies(SLIDE + GAP).items()})]
    bad['屏 + PCB 垂直放进前壳的过程'] = drop
    # 合盖过程：后盖垂直往下放，定位柱要直着插进 PCB 的孔；路上不能碰器件、屏、前壳
    cn, dn = cover(), {k: v for k, v in d.items() if k not in ('电池', '喇叭')}
    path = []
    for dz in (0.2, 0.5, 0.8, 1.5, 3.0, 5.0, 8.0):
        cz = cn.translate((0, 0, dz))
        path += [f'抬高 {dz} 时{v}' for v in clash(cz, dn) + clash(cz, {'前壳': f})]
    bad['后盖垂直放下的过程'] = path
    # 拨杆版：拨柄（扇形 + 拨杆）左右转到底，扫过的地方不能有板上的其他器件（EDA 只查静止时的外框，查不到这个）
    if JOG:
        bad['拨柄左右转动扫过的范围×板上其他器件'] = clash(jog_sweep(), {k: v for k, v in d.items() if k != 'SW1'})
        tv = jog_shutter_travel()
        for k, dxs in (('左', -tv), ('中', 0.0), ('右', tv)):
            bad[f'滑车{k}位（{dxs:+.2f}）×前壳'] = clash(jog_shutter(dxs), {'前壳': f})
            bad[f'滑车{k}位（{dxs:+.2f}）×帽子'] = clash(jog_shutter(dxs), {'帽子': jog_switch()})
    # 空壳试装：后盖直接坐在墙顶上，墙顶就是限位 —— 压低 0.05 时除墙顶外不能碰前壳
    top = box(X0 - 1, Y0 - 1, Z_SHELL - 0.06, X1 + 1, Y1 + 1, Z_SHELL)
    bad['后盖压低 0.05 时除墙顶外'] = clash(cn.translate((0, 0, -0.05)), {'前壳': f.cut(top)})
    ok = True
    for k, v in bad.items():
        print(f'检查 {k}：' + ('没有碰撞' if not v else '碰到 ' + '、'.join(v)))
        ok = ok and not v
    # STEP 用装配坐标；STL 摆成打印方向：前壳面框朝下（本来就是），后盖翻过来外表面朝下，底面都在 z = 0
    placed = {}
    for name, obj in (('front', shell), ('cover', c)):
        cq.exporters.export(obj, os.path.join(OUT, name + '.step'))
        p = obj if name == 'front' else obj.rotate((0, 0, 0), (1, 0, 0), 180)
        p = p.translate((0, 0, -p.val().BoundingBox().zmin))
        cq.exporters.export(p, os.path.join(OUT, name + '.stl'), tolerance=0.01, angularTolerance=0.1)
        placed[name] = p
    parts = [placed['front'].val()]
    fb, cb = placed['front'].val().BoundingBox(), placed['cover'].val().BoundingBox()
    cov = placed['cover'].translate((fb.xmin - cb.xmin, fb.ymin - 6.0 - cb.ymax, 0))
    parts.append(cov.val())
    cap = jog_cap() if JOG else None
    cp = None
    if cap is not None:
        cq.exporters.export(cap, os.path.join(OUT, 'cap.step'))
        cp = cap.rotate((0, 0, 0), (1, 0, 0), -90)          # 打印方向：开口朝上，腔内不用支撑
        cp = cp.translate((0, 0, -cp.val().BoundingBox().zmin))
        cq.exporters.export(cp, os.path.join(OUT, 'cap.stl'), tolerance=0.01, angularTolerance=0.1)
    shp = None
    if JOG:
        sh = jog_shutter()
        cq.exporters.export(sh, os.path.join(OUT, 'shutter.step'))
        shp = sh.rotate((0, 0, 0), (1, 0, 0), -90)          # 打印方向：内腔朝上
        shp = shp.translate((0, 0, -shp.val().BoundingBox().zmin))
        cq.exporters.export(shp, os.path.join(OUT, 'shutter.stl'), tolerance=0.01, angularTolerance=0.1)
    if btns:
        # 按钮打印方向：凸缘贴推杆那面朝下平放（y → z），三个排在后盖下面
        bl = []
        for i, b in enumerate(btns):
            p = b.rotate((0, 0, 0), (1, 0, 0), 90)
            bb = p.val().BoundingBox()
            bl.append(p.translate((-bb.center.x + i * (BTN_FL[0] + 4.0), -bb.center.y, -bb.zmin)))
        bset = cq.Compound.makeCompound([q.val() for q in bl])
        cq.exporters.export(cq.Workplane('XY').add(bset), os.path.join(OUT, 'buttons.stl'), tolerance=0.01, angularTolerance=0.1)
        cv = cov.val().BoundingBox()
        parts.append(bset.translate(cq.Vector(fb.xmin + 4.0 - bset.BoundingBox().xmin, cv.ymin - 6.0 - bset.BoundingBox().ymax, 0)))
    if cp is not None:
        pb_ = cp.val().BoundingBox()
        parts.append(cp.val().translate(cq.Vector(fb.xmin - pb_.xmin, cov.val().BoundingBox().ymin - 6.0 - pb_.ymax, 0)))
    if shp is not None:
        sb_ = shp.val().BoundingBox()
        parts.append(shp.val().translate(cq.Vector(fb.xmax - sb_.xmax, cov.val().BoundingBox().ymin - 6.0 - sb_.ymax, 0)))
    # 摆在一块板上一起打（plate.stl）：后盖在前壳下面、按钮和帽子的后盖下面，各隔 6mm；整体挪到板子中间
    plate = cq.Compound.makeCompound(parts)
    pb = plate.BoundingBox()
    plate = plate.translate(cq.Vector(128 - (pb.xmin + pb.xmax) / 2, 128 - (pb.ymin + pb.ymax) / 2, 0))
    cq.exporters.export(cq.Workplane('XY').add(plate), os.path.join(OUT, 'plate.stl'), tolerance=0.01, angularTolerance=0.1)
    print(f'一起打：{os.path.relpath(os.path.join(OUT, "plate.stl"), ROOT)}（前壳 + 后盖' + (' + 拨杆帽子 + 滑盖' if JOG else ' + 三个按钮') + f'），占 {pb.xlen:.1f} × {pb.ylen:.1f}mm，放在 256 × 256 板子中间' + ('' if JOG else f'；按钮单独：{os.path.relpath(os.path.join(OUT, "buttons.stl"), ROOT)}'))
    asm = cq.Assembly()
    asm.add(shell, name='front', color=cq.Color(0.85, 0.85, 0.82, 0.5))
    asm.add(c, name='cover', color=cq.Color(0.75, 0.68, 0.5, 1))
    for i, b in enumerate(btns):
        asm.add(b, name=f'button_{i + 1}', color=cq.Color(0.9, 0.5, 0.2, 1))
    if cap is not None:
        asm.add(cap, name='cap', color=cq.Color(0.95, 0.55, 0.25, 1))
    alias = {'屏': 'screen', '电池': 'battery', '喇叭': 'speaker'}
    for k, v in d.items():
        col = {'PCB': (0.2, 0.45, 0.3), '屏': (0.15, 0.2, 0.3), '电池': (0.3, 0.5, 0.8), '喇叭': (0.45, 0.3, 0.25)}.get(k, (0.3, 0.3, 0.3))
        asm.add(v, name='dummy_' + alias.get(k, k).replace('+', 'p').replace('−', 'n'), color=cq.Color(*col, 1))
    asm.save(os.path.join(OUT, 'assembly.step'))
    # 预览图（SVG 线框）
    for name, obj, dirn in (('front_back', f, (0, 0, 1)), ('front_face', f, (0, 0, -1)), ('front_iso', f, (1, 1.2, 1.4)), ('cover_inside', c, (0, 0, -1)), ('cover_iso', c, (-1, -1.2, -1.2))):
        cq.exporters.export(obj, os.path.join(OUT, f'preview-{name.replace("_", "-")}.svg'), opt={'projectionDir': dirn, 'width': 900, 'height': 500, 'showHidden': False, 'strokeWidth': 0.15})
    fig = doc_figure(shell, c, btns, d, os.path.join(DOC, 'enclosure-3d.svg'))
    print(f'输出 {os.path.relpath(OUT, ROOT)}/：front、cover（.step / .stl）' + ('、cap、shutter' if JOG else '、buttons') + '、plate.stl、assembly.step、preview-*.svg；文档图 ' + os.path.relpath(fig, ROOT))
    return ok

if __name__ == '__main__':
    sys.stdout.reconfigure(encoding='utf-8')
    sys.exit(0 if main() else 1)
