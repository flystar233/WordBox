// 单词机原理图：8 张图画成 SVG，由 tools/build.js 嵌进网页。画法和连通检查从提醒条（notify-bar）的 tools/schematic.js 移植。
// 同一张图里的连接画成导线；没接导线的引脚自动画网络标签，同名即相连。坐标是 SVG 用户单位。
// 两端器件：two(类型, 位号, 取值, x, y, 方向, 网络1, 网络2)，方向 v = 网络1 在上，u = 在下，h = 在左，hr = 在右；二极管网络1 是阳极。
// 导线 wire(网络, 点…)：点可以是 '位号.引脚' 或 [x, y]，相邻两点不在一条线上时先横后竖。
// 功能分区 group(x, y, 宽, 高, 标签, 标签位置 tl / bl / tr / br)：淡色虚线框；图下的说明用 desc(文字)，自动换行排在图下面。
// 每张图外面加图框，右下角是标题栏（项目、图名、第几张）。
// 引脚号、网络名以 README 第 5 节 GPIO 表为准；★ 是还要按规格书核对的。
const POWER = new Set(['+5V', 'VSYS', 'BAT', '3V3', 'VDD_SPI', 'SCR_3V3']);
const NC = 'NC';
const PROJECT = '单词机 word-card · v0.4';

const sheets = [];
// h 是画图区的高度（不含图下的说明和标题栏）
const sheet = (id, title, w, h, items) => sheets.push({ id, title, w, h, items });
const two = (t, ref, val, x, y, o, n1, n2, lp) => ({ k: 'two', t, ref, val, x, y, o, n: [n1, n2], lp });
// 芯片：L、R 是左右两边的引脚 [脚号, 名称, 网络]；opt.T、opt.B 是上下两边的引脚 [脚号, 名称, 网络, 距左边框的距离]；
// opt.pitch 左右引脚间距（默认 20），opt.r0 第一行离上边框的距离，opt.h 方框高度，opt.vx/vy 型号文字位置
const ic = (ref, val, x, y, w, L, R, opt) => ({ k: 'ic', ref, val, x, y, w, L, R: R || [], o: opt || {} });
const tp = (ref, x, y, net, val) => ({ k: 'tp', ref, x, y, net, val });
const port = (net, x, y, dx, dy) => ({ k: 'port', net, x, y, dx, dy });
const wire = (net, ...pts) => ({ k: 'wire', net, pts });
const note = (x, y, text) => ({ k: 'note', x, y, text });
const group = (x, y, w, h, label, pos) => ({ k: 'group', x, y, w, h, label, pos: pos || 'tl' });
const desc = text => ({ k: 'desc', text });
// 电源轨：轨上挂一排对地电容
const rail = (net, y, caps) => caps.flatMap(([ref, val, x]) => [two('C', ref, val, x, y + 50, 'v', net, 'GND'), wire(net, [x, y], ref + '.1')]);

// ---------- SCH1：USB-C 输入与保护 ----------
sheet('usb', 'USB-C 输入与保护', 900, 400, [
  group(30, 36, 470, 268, 'USB-C 座 + CC 下拉'),
  ic('USB0', 'USB-C 16P 母座', 200, 70, 150,
    [['A1B12', 'GND', 'GND'], ['A4B9', '+5V', '+5V'], ['A5', 'CC1', 'CC1'], ['A6', 'DP1', 'USB_DP'], ['A7', 'DN1', 'USB_DN'], ['A8', 'SBU1', NC], ['SH', '外壳', 'GND']],
    [['B1A12', 'GND', 'GND'], ['B4A9', '+5V', '+5V'], ['B5', 'CC2', 'CC2'], ['B6', 'DP2', 'USB_DP'], ['B7', 'DN2', 'USB_DN'], ['B8', 'SBU2', NC]], { pitch: 25 }),
  two('R', 'R2', '5.1k', 80, 200, 'v', 'CC1', 'GND'), wire('CC1', 'USB0.A5', [80, 140], 'R2.1'),
  two('R', 'R1', '5.1k', 440, 200, 'v', 'CC2', 'GND'), wire('CC2', 'USB0.B5', [440, 140], 'R1.1'),
  group(550, 80, 310, 165, '+5V 滤波 + TVS', 'br'),
  two('C', 'C34', '1µF', 580, 175, 'v', '+5V', 'GND'), wire('+5V', [580, 115], 'C34.1'), two('C', 'C35', '10µF', 640, 175, 'v', '+5V', 'GND'), two('TVS', 'D3', 'SMF5.0A', 720, 175, 'u', 'GND', '+5V'),
  wire('+5V', 'USB0.B4A9', [640, 115], [720, 115], [800, 115]), wire('+5V', [640, 115], 'C35.1'), wire('+5V', [720, 115], 'D3.K'),
  port('+5V', 800, 115, 1, 0),
  group(505, 262, 330, 128, 'USB ESD', 'tl'),
  ic('D1', 'USBLC6-2SC6', 600, 280, 120, [['6', 'I/O1', 'USB_DN'], ['5', '+5V', '+5V'], ['4', 'I/O2', 'USB_DP']], [['1', 'I/O1', 'USB_DN'], ['2', 'GND', 'GND'], ['3', 'I/O2', 'USB_DP']], { pitch: 25, vx: 730, vy: 383 }),
  desc('R2、R1 是 USB-C 受电端的 CC 下拉，没有它们 C 口对 C 口的充电器不给电。'),
  desc('D1 的 1、6 脚内部相通（I/O1），3、4 脚相通（I/O2）：D+ 从 4 脚进、3 脚出，D− 从 6 脚进、1 脚出，直通到 C3 的 GPIO19、GPIO18，不加串联电阻 ★ 按乐鑫参考设计核对。')
]);

// ---------- SCH2：充电、电源路径、LDO、电池采样 ----------
// 上排：充电（含电池焊盘）、电源路径；下排：充电灯、LDO、电池采样
sheet('power', '充电、电源路径、LDO 与电池采样', 1060, 625, [
  group(12, 36, 610, 300, '充电 SGM4056 · 电池焊盘'),
  ic('U1', 'SGM4056-6.8YTDE8G', 200, 70, 130, [['1', 'VIN', '+5V'], ['2', 'PPR#', NC], ['3', 'CHG#', 'CHG'], ['4', 'EN#', NC]],
    [['8', 'BAT', 'BAT'], ['7', 'IREF', 'IREF'], ['6', 'IMIN', 'IMIN'], ['5', 'GND', 'GND']], { pitch: 25, B: [['9', 'EP', 'GND', 65]], vx: 200, vy: 238 }),
  port('+5V', 60, 90, -1, 0), two('C', 'C3', '1µF', 110, 150, 'v', '+5V', 'GND'),
  wire('+5V', [60, 90], [110, 90], 'U1.1'), wire('+5V', [110, 90], 'C3.1'),
  two('R', 'R6', '1M', 400, 175, 'v', 'IMIN', 'GND'), two('R', 'R4', '33k', 460, 175, 'v', 'IREF', 'IREF2'),
  two('R', 'R5', '51k', 460, 265, 'v', 'IREF2', 'GND'), wire('IREF2', 'R4.2', 'R5.1'),
  wire('IMIN', 'U1.6', [400, 140], 'R6.1'), wire('IREF', 'U1.7', [460, 115], 'R4.1'),
  two('C', 'C4', '1µF', 520, 150, 'v', 'BAT', 'GND'),
  wire('BAT', 'U1.8', [520, 90], [580, 90]), wire('BAT', [520, 90], 'C4.1'), port('BAT', 580, 90, 1, 0),
  tp('BT+', 535, 300, 'BAT', '电池 +'), tp('BT−', 585, 300, 'GND', '电池 −'),
  // 电源路径：插 USB 时 +5V 经 D2 供 VSYS、Q1 关断；拔掉后 R3 把栅极拉低、Q1 导通，电池供 VSYS
  group(650, 106, 395, 285, '电源路径', 'bl'),
  ic('Q1', 'AO3401A', 740, 200, 70, [['3', 'D', 'BAT']], [['2', 'S', 'VSYS']], { B: [['1', 'G', '+5V', 35]], rx: 740, ry: 192, vx: 758, vy: 192 }),
  port('BAT', 680, 220, -1, 0), wire('BAT', [680, 220], 'Q1.3'),
  two('SD', 'D2', 'RB168MM-40TR', 775, 150, 'h', '+5V', 'VSYS', 'a'), port('+5V', 700, 150, -1, 0), wire('+5V', [700, 150], 'D2.A'),
  wire('VSYS', 'D2.K', [860, 150], [860, 220]), wire('VSYS', 'Q1.2', [860, 220], [920, 220]), port('VSYS', 920, 220, 1, 0),
  two('R', 'R3', '10k', 775, 320, 'v', '+5V', 'GND'), wire('+5V', 'Q1.1', 'R3.1'), wire('+5V', [775, 275], [830, 275]), port('+5V', 830, 275, 1, 0),
  // 充电灯：+5V → R7 → LED1 → CHG#，充电时 CHG# 拉低灯亮
  group(12, 356, 190, 262, '充电灯', 'tr'),
  port('+5V', 80, 398, 0, -1), two('R', 'R7', '2k', 80, 440, 'v', '+5V', 'CHG_LED'), two('D', 'LED1', 'GL0602UR01 红', 80, 520, 'v', 'CHG_LED', 'CHG'),
  wire('+5V', [80, 398], 'R7.1'), wire('CHG_LED', 'R7.2', 'LED1.A'), wire('CHG', 'LED1.K', [80, 585], [140, 585]), port('CHG', 140, 585, 1, 0),
  // LDO：VSYS → U2 → 3V3，CE 接 VIN 常开
  group(214, 416, 540, 202, 'LDO HE9073', 'tl'),
  ic('U2', 'HE9073A33M5R', 420, 450, 120, [['1', 'VIN', 'VSYS'], ['3', 'CE', 'VSYS'], ['2', 'GND', 'GND']], [['5', 'VOUT', '3V3'], ['4', 'NC', NC]]),
  port('VSYS', 268, 470, -1, 0), two('C', 'C1', '10µF', 320, 535, 'v', 'VSYS', 'GND'),
  wire('VSYS', [268, 470], [320, 470], 'U2.1'), wire('VSYS', [320, 470], 'C1.1'), wire('VSYS', 'U2.3', [360, 490], [360, 470]),
  two('C', 'C2', '10µF', 640, 535, 'v', '3V3', 'GND'),
  wire('3V3', 'U2.5', [640, 470], [705, 470]), wire('3V3', [640, 470], 'C2.1'), port('3V3', 705, 470, 1, 0),
  // 电池采样：1M / 1M 分压，C5 给 ADC 采样供电荷
  group(774, 410, 274, 208, '电池采样', 'bl'),
  port('BAT', 870, 432, 0, -1), two('R', 'R8', '1M', 870, 475, 'v', 'BAT', 'VBAT_ADC'), two('R', 'R9', '1M', 870, 560, 'v', 'VBAT_ADC', 'GND'),
  two('C', 'C5', '100nF', 940, 560, 'v', 'VBAT_ADC', 'GND'),
  wire('BAT', [870, 432], 'R8.1'), wire('VBAT_ADC', 'R8.2', 'R9.1'), wire('VBAT_ADC', [870, 515], [940, 515], 'C5.1'),
  wire('VBAT_ADC', [940, 515], [980, 515]), port('VBAT_ADC', 980, 515, 1, 0),
  desc('充电电流 ≈ 12230 ÷ (R4 + R5)(kΩ) − 8 ≈ 138mA（33k + 51k 串联，300mAh 电池约 0.46C）；截止电流 ≈ 10169 ÷ R6(kΩ) − 0.8 ≈ 9.4mA。EN# 内部下拉，悬空即使能；PPR# 不用。'),
  desc('电源路径：插 USB 时 +5V 经 D2 供 VSYS、Q1 关断；拔掉后 R3 把栅极拉低，Q1 导通，电池供 VSYS。充电时 CHG# 拉低，LED1 亮。'),
  desc('D2 电池供电时一直反偏（约 4V），漏电直接算进待机电流，要用低漏电的：RB168MM-40TR；备选 RB168MM-60TR，或硅管 SM4007PL（插 USB 时压降大约 0.4V，不影响）。不能用 DSS34 这类普通肖特基。'),
  desc('U2 脚位按 SOT-23-5 常见排法（1 VIN、2 GND、3 CE、4 NC、5 VOUT）★ 按 HE9073 规格书核对；CE 接 VIN 常开。C5 贴 C3 的 8 脚（GPIO3），R8 / R9 离远一点没关系。')
]);

// ---------- SCH3：ESP32-C3 主控 ----------
// 脚名和排列顺序按乐鑫官方符号：左 1～8 从上往下，下 9～16 从左往右，右 24～17 从上往下，上 33～25 从左往右（EP 在左上）；
// 功能名和 GPIO 编号是同一个脚，比如 XTAL_32K_P = GPIO0、MTMS = GPIO4、U0RXD = GPIO20
const U1L = [['1', 'LNA_IN', 'RF_IN'], ['2', 'VDD3P3', '3V3'], ['3', 'VDD3P3', '3V3'], ['4', 'XTAL_32K_P (GPIO0)', 'KEY3'],
  ['5', 'XTAL_32K_N (GPIO1)', 'KEY2'], ['6', 'GPIO2', 'KEY1'], ['7', 'CHIP_EN', 'EN'], ['8', 'GPIO3', 'VBAT_ADC']];
const U1R = [['24', 'SPIQ', 'FL_DO'], ['23', 'SPID', 'FL_DI'], ['22', 'SPICLK', 'FL_CLK'], ['21', 'SPICS0', 'FL_CS'],
  ['20', 'SPIWP', 'FL_WP'], ['19', 'SPIHD', 'FL_HOLD'], ['18', 'VDD_SPI', 'VDD_SPI'], ['17', 'VDD3P3_CPU', '3V3']];
const U1B = [['9', 'MTMS (GPIO4)', 'LCD_MOSI'], ['10', 'MTDI (GPIO5)', 'LCD_SCLK'], ['11', 'VDD3P3_RTC', '3V3'], ['12', 'MTCK (GPIO6)', 'LCD_CS'],
  ['13', 'MTDO (GPIO7)', 'LCD_DC'], ['14', 'GPIO8', 'SCR_PWR'], ['15', 'GPIO9', 'BOOT'], ['16', 'GPIO10', 'LCD_RST']].map((p, i) => p.concat(20 + i * 30));
const U1T = [['33', 'EP', 'GND'], ['32', 'VDDA', '3V3'], ['31', 'VDDA', '3V3'], ['30', 'XTAL_P', 'XTAL_P'], ['29', 'XTAL_N', 'XTAL_N'],
  ['28', 'U0TXD (GPIO21)', 'AUD_PWM'], ['27', 'U0RXD (GPIO20)', 'AMP_EN'], ['26', 'GPIO19', 'USB_DP'], ['25', 'GPIO18', 'USB_DN']].map((p, i) => p.concat(20 + i * 30));
sheet('mcu', 'ESP32-C3 主控', 1100, 800, [
  ic('U3', 'ESP32-C3', 450, 200, 280, U1L, U1R, { pitch: 26, r0: 66, h: 320, T: U1T, B: U1B, vx: 560, vy: 372, rx: 560, ry: 354 }),
  note(560, 390, 'QFN-32，不带 Flash'),
  // 左上：3V3 去耦；右上：VDD_SPI 去耦
  group(20, 38, 380, 162, '3V3 去耦（贴各电源脚）', 'bl'),
  port('3V3', 40, 60, 0, -1), wire('3V3', [40, 60], [100, 60], [160, 60], [220, 60], [280, 60], [340, 60]),
  ...rail('3V3', 60, [['C18', '10µF', 100], ['C19', '100nF', 160], ['C20', '100nF', 220], ['C21', '100nF', 280], ['C22', '100nF', 340]]),
  group(790, 38, 200, 162, 'VDD_SPI 去耦', 'bl'),
  port('VDD_SPI', 860, 60, -1, 0), wire('VDD_SPI', [860, 60], [920, 60]), ...rail('VDD_SPI', 60, [['C13', '1µF', 920]]),
  // 左下：复位、BOOT、GPIO2 上拉（框的右边让开 C3 底边的引脚标签）
  group(20, 498, 426, 270, '复位 · 下载 · GPIO2 上拉', 'bl'),
  two('R', 'R12', '10k', 90, 560, 'v', '3V3', 'EN'), two('C', 'C23', '1µF', 160, 640, 'v', 'EN', 'GND'), two('SW', 'RESET', '复位键', 230, 640, 'v', 'EN', 'GND'),
  wire('EN', 'R12.2', [90, 610], 'C23.1'), wire('EN', [160, 610], 'RESET.1'), wire('EN', [230, 610], [300, 610]), port('EN', 300, 610, 1, 0),
  two('SW', 'BOOT', '下载键', 370, 640, 'v', 'BOOT', 'GND'), wire('BOOT', 'BOOT.1', [405, 610]), port('BOOT', 405, 610, 1, 0),
  two('R', 'R13', '10k', 370, 560, 'v', '3V3', 'BOOT'), wire('BOOT', 'R13.2', 'BOOT.1'),
  two('R', 'R14', '10k', 300, 700, 'v', '3V3', 'KEY1'),
  // 右下：晶振。X1 是 3225 四脚晶振：1、3 脚是晶体两端，2、4 脚接地
  group(575, 615, 500, 178, '晶振 40MHz', 'tl'),
  ic('X1', '40MHz ±10ppm CL 12pF', 830, 650, 60, [['1', '', 'XTAL_L']], [['3', '', 'XTAL_N']], { r0: 15, B: [['2', 'GND', 'GND', 15], ['4', 'GND', 'GND', 45]], rx: 830, ry: 642, vx: 852, vy: 642 }),
  two('C', 'C17', '18pF ★调', 770, 730, 'v', 'XTAL_L', 'GND'), two('C', 'C15', '18pF ★调', 950, 730, 'v', 'XTAL_N', 'GND'),
  port('XTAL_P', 640, 665, -1, 0), two('L', 'L1', '24nH ★', 700, 665, 'h', 'XTAL_P', 'XTAL_L', 'b'), wire('XTAL_P', [640, 665], 'L1.1'),
  wire('XTAL_L', 'L1.2', [770, 665], 'X1.1'), wire('XTAL_L', [770, 665], 'C17.1'),
  wire('XTAL_N', 'X1.3', [950, 665], [1000, 665]), wire('XTAL_N', [950, 665], 'C15.1'), port('XTAL_N', 1000, 665, 1, 0),
  desc('去耦：C18、C19 贴 2、3 脚（VDD3P3），C20 贴 17 脚，C21 贴 11 脚（VDD3P3_RTC），C22 贴 31、32 脚（VDDA）；C13 贴 18 脚（VDD_SPI，给 Flash 供电）。'),
  desc('EN：R12 上拉 + C23 延时，C23 贴 7 脚。BOOT（GPIO9）由 R13 10k 上拉，按住 BOOT 再按 RESET 进下载模式。GPIO2、GPIO8 是 strapping，上电要高：GPIO2 由 R14 上拉，GPIO8 由屏电源开关图里的 R11 上拉。'),
  desc('GPIO21（UART0 TX）改作音频 SDM 输出，启动日志走 USB 串口；GPIO20（UART0 RX）接功放 CTRL。EP（33 脚）接地，下面打 ≥ 9 个地孔。'),
  desc('屏 5 根线都在 C3 上边：GPIO10 = RST、GPIO7 = DC、GPIO6 = CS、GPIO5 = SCLK、GPIO4 = MOSI，从左到右对上 FPC 10～14 脚。'),
  desc('L1（24nH）照提醒条串在 XTAL_P 上，C17 接在 L1 和晶振之间；C3 是否需要按乐鑫检查清单核对 ★，不要就贴 0Ω。')
]);

// ---------- SCH4：外挂 Flash ----------
sheet('flash', '外挂 Flash（W25Q128JVSIQ）', 780, 230, [
  ic('U4', 'W25Q128JVSIQ（SOP-8 208mil）', 330, 60, 150, [['1', '/CS', 'FL_CS'], ['2', 'DO (IO1)', 'FL_DO'], ['3', '/WP (IO2)', 'FL_WP'], ['4', 'GND', 'GND']],
    [['8', 'VCC', 'VDD_SPI'], ['7', '/HOLD (IO3)', 'FL_HOLD'], ['6', 'CLK', 'FL_CLK'], ['5', 'DI (IO0)', 'FL_DI']], { pitch: 30 }),
  two('C', 'C14', '100nF', 640, 130, 'v', 'VDD_SPI', 'GND'),
  wire('VDD_SPI', 'U4.8', [640, 80], [700, 80]), wire('VDD_SPI', [640, 80], 'C14.1'), port('VDD_SPI', 700, 80, 1, 0),
  desc('六根线直接接 C3 的 19～24 脚，四线模式，不串电阻、不加上拉。VCC 接 VDD_SPI（C3 的 18 脚），深睡时 VDD_SPI 断电，Flash 不耗电。C14 贴 8 脚。'),
  desc('SOP-8 208mil 没有底部焊盘，烙铁就能焊。同封装可换兆易 GD25Q128ESIGR，脚位相同。')
]);

// ---------- SCH5：射频 ----------
sheet('rf', '射频（π 型匹配 + 贴片天线）', 900, 210, [
  group(8, 36, 312, 168, 'π 型匹配（贴 C3 的 1 脚）', 'br'),
  port('RF_IN', 60, 80, -1, 0),
  two('C', 'C25', '1.2pF ★调', 110, 140, 'v', 'RF_IN', 'GND'), two('L', 'L2', '2.7nH ★调', 190, 80, 'h', 'RF_IN', 'RF_ANT', 'a'),
  two('C', 'C24', '1.2pF ★调', 270, 140, 'v', 'RF_ANT', 'GND'),
  wire('RF_IN', [60, 80], [110, 80], 'L2.1'), wire('RF_IN', [110, 80], 'C25.1'),
  wire('RF_ANT', 'L2.2', [270, 80], 'U5.1'), wire('RF_ANT', [270, 80], 'C24.1'),
  note(345, 72, '—— 50Ω 共面波导 ——'),
  group(522, 36, 240, 138, '天线', 'br'),
  ic('U5', 'RFANT5220110A0T', 560, 60, 110, [['1', '馈电', 'RF_ANT'], ['2', '固定焊盘', NC]], [], { vx: 560, vy: 130 }),
  desc('C25、L2、C24 初值 1.2pF / 2.7nH / 1.2pF（和提醒条一样，从芯片看约 37 − j3Ω，接近 35Ω 共轭点），C3 的目标阻抗按《ESP32-C3 硬件设计指南》核对 ★。射频电容用 C0G，电感用高 Q 绕线或薄膜型。'),
  desc('天线 U5 用提醒条同款华新科 RFANT5220110A0T（5.2 × 2.0mm），本身谐振在 2.45GHz，天线端不加匹配；2 脚是固定焊盘，孤立不接；天线周围所有层净空。')
]);

// ---------- SCH6：屏 FPC 与屏电源开关 ----------
const FPCP = [['1', 'NC', NC], ['2', 'NC', NC], ['3', 'NC', NC], ['4', 'NC', NC], ['5', 'VCC(I-O)', 'SCR_3V3'], ['6', 'NC', NC], ['7', 'NC', NC], ['8', 'NC', NC],
  ['9', 'NC', NC], ['10', 'LCD_RES', 'LCD_RST'], ['11', 'LCD_D/C', 'LCD_DC'], ['12', 'LCD_CS', 'LCD_CS'], ['13', 'LCD_SCLK', 'LCD_SCLK'], ['14', 'LCD_SDI', 'LCD_MOSI'],
  ['15', 'IOVCC', 'SCR_3V3'], ['16', 'VCI', 'SCR_3V3'], ['17', 'GND', 'GND'], ['18', 'VGH', 'VGH'], ['19', 'NC', NC], ['20', 'V1V', 'V1V'], ['21', 'AVDD', 'AVDD'],
  ['22', 'VNV', 'VNV'], ['23', 'NC', NC], ['24', 'VGL', 'VGL']];
sheet('lcd', '屏 FPC 与屏电源开关', 1000, 630, [
  group(662, 8, 330, 618, '屏 FPC 座（贴屏面）', 'tr'),
  ic('FPC2', 'GT-F0508SR10-24S0101', 760, 40, 110, FPCP, [['MP', '固定脚', 'GND']], { pitch: 22, vx: 760, vy: 604 }),
  // 屏电源开关：GPIO8（SCR_PWR）低 → Q2 导通 → SCR_3V3 有电
  group(40, 36, 520, 256, '屏电源开关 Q2', 'bl'),
  ic('Q2', 'AO3401A', 300, 80, 70, [['2', 'S', '3V3']], [['3', 'D', 'SCR_3V3']], { B: [['1', 'G', 'SCR_G', 35]], rx: 300, ry: 72, vx: 318, vy: 72 }),
  wire('SCR_3V3', 'Q2.3', [470, 100]), port('SCR_3V3', 470, 100, 1, 0),
  two('R', 'R11', '1M', 110, 140, 'v', '3V3', 'SCR_G'), two('C', 'C16', '10nF', 420, 140, 'v', 'SCR_3V3', 'SCR_G'),
  wire('SCR_G', 'Q2.1', [335, 170], 'R11.2'), wire('SCR_3V3', [420, 100], 'C16.1'), wire('SCR_G', 'C16.2', [335, 170]),
  two('R', 'R10', '10k', 335, 230, 'v', 'SCR_G', 'SCR_PWR'), wire('SCR_G', [335, 170], 'R10.1'),
  // 屏的去耦和电荷泵电容
  group(40, 312, 610, 150, '去耦（C12、C11、C26）· 电荷泵电容（C6～C10）', 'bl'),
  two('C', 'C12', '1µF', 100, 390, 'v', 'SCR_3V3', 'GND'), two('C', 'C11', '1µF', 170, 390, 'v', 'SCR_3V3', 'GND'), two('C', 'C26', '1µF', 240, 390, 'v', 'SCR_3V3', 'GND'),
  two('C', 'C6', '1µF', 320, 390, 'v', 'VGH', 'GND'), two('C', 'C7', '1µF', 390, 390, 'v', 'V1V', 'GND'), two('C', 'C8', '1µF', 460, 390, 'v', 'AVDD', 'GND'),
  two('C', 'C9', '1µF', 530, 390, 'v', 'VNV', 'GND'), two('C', 'C10', '1µF', 600, 390, 'v', 'VGL', 'GND'),
  desc('Q2 是 P 沟道：GPIO8 拉低时导通给屏供电，长时间不按就拉高断电。R11 把栅极拉到 3V3，上电、复位时默认关断，同时让 GPIO8 上电是高电平（strapping）。'),
  desc('C16 接栅极和漏极（米勒电容），R10 限流：屏 3V3 约 0.2ms 慢慢升上去，给 C12、C11、C26（共 3µF）充电约 50mA，3V3 不掉 ★ 调。副作用：刚上电时 GPIO8 可能晚一点才到高电平，只影响"按住 BOOT 再插电"进下载。'),
  desc('C12 贴 FPC 座 15 脚，C11 贴 16 脚，C26 贴 5 脚。C6～C10 是屏内部电荷泵的输出电容，只接电容不接电源，容值先按 1µF（50V），等规格书参考电路核对 ★。'),
  desc('FPC2 装在 PCB 贴屏那面（高 1.0），屏 FPC 折到屏背面插进来，1 脚在靠按键那边 ★ EDA 核对。屏断电时，屏的信号脚（GPIO4、5、6、7、10）都设成低电平或输入。')
]);

// ---------- SCH7 备选：TM-2023 侧拨开关（一个开关代替 SW3、SW6、SW1）----------
// TM-2023 脚位（XKB 规格书 CODE TABLE + Circuit Diagram）：C 公共端；左拨（CCW）C–1 通，右拨（CW）C–2 通，按下 C–T 通
// 符号按嘉立创 EDA 官方库（C318951，符号 TM-2023，封装 SW-SMD_TM-2023-1）：左边 1、C，右边 2、T，下边 3、4、6、5（固定焊盘）；脚名就是脚号
const KEYS_JOG = [
  group(170, 24, 430, 190, 'SW1 侧拨开关（C 是公共端）', 'br'),
  ic('SW1', 'TM-2023 · SW-SMD_TM-2023-1（C318951）', 310, 70, 150, [['1', '', 'KEY1'], ['C', '', 'GND']], [['2', '', 'KEY3'], ['T', '', 'KEY2']],
    { pitch: 30, B: [['3', '', 'GND', 30], ['4', '', 'GND', 60], ['6', '', 'GND', 90], ['5', '', 'GND', 120]], rx: 310, ry: 48, vx: 345, vy: 48 }),
  note(625, 142, '右拨 → 1–C 通 → KEY1（下 · GPIO2）'),
  note(625, 112, '按下 → T–C 通 → KEY2（菜单 · GPIO1）'),
  note(625, 82, '左拨 → 2–C 通 → KEY3（上 · GPIO0）'),
  note(625, 172, '3、4、5、6：固定焊盘，接地'),
  desc('SW1 是 XKB TM-2023 侧拨开关（立创 C318951），符号、脚号按嘉立创 EDA 官方库（封装 SW-SMD_TM-2023-1）。一个开关代替三按键版的 SW3、SW6、SW1：左拨 = 上（KEY3），按下 = 菜单（KEY2），右拨 = 下（KEY1），C 接地（左右是拿在手里、按键边朝上时看的）。网络名、GPIO、上拉都和三按键版一样，主控图不用改：KEY1 = GPIO2 还是由 R14 上拉，KEY2、KEY3 用芯片内部上拉；三个脚都在 GPIO0～5 里，能深睡唤醒。'),
  desc('拨杆左右最多各摆 20°，拨过约 15° 才接通，松手回中；拨杆力 100 ± 30gf，按压力 250 ± 50gf（EVQPUC02K 是 2.2N）。拿在手里按键边朝上时，按推算往左拨是 CW（2–C）、往右拨是 CCW（1–C），要用实物确认 ★：规格书正视图的脚序（2、T、C、1）和官方封装（1、C、T、2）左右相反，像是从底面看的。到货后用万用表量，反了在固件里对调 KEY1、KEY3，不用改板。'),
  desc('官方封装：1、C、T、2 一排 1.0 × 1.3mm，间距 2mm；3、4 在两侧（0.9 × 3.0），5、6 是靠拨杆那侧的两个 45° 斜焊盘（1.2 × 0.8）；拨杆朝 5、6 那边伸出。两个 ø1.1 非金属化孔（间距 3.8mm）给定位柱，穿 4 层，内层走线绕开。'),
  desc('3～6 是金属盖的焊脚，接地，手指碰拨杆时的静电从这里走。本体 9.5 × 9.5mm、厚 1.65mm，贴元件面（L1）板边放，拨杆伸出板边。'),
  desc('往右拨着不松手上电会让 GPIO2 变低，影响启动，固件里注明（和三按键版按住 SW3 一样）。')
];

// ---------- SCH7：按键（主版本 · 三个侧按键）----------
// 三按键版是主版本，BOM、布局对表都按这一版；拨杆版（TM-2023）作为备选，网页上按键那张图可以切换。
const variants = [];
const variant = (id, key, name, title, w, h, items) => variants.push({ id, key, name, sh: { id, title, w, h, items, project: PROJECT + ' · ' + name } });
sheet('keys', '按键（三个侧按键 EVQPUC02K）', 860, 150, [
  ...[['SW3', 'KEY1', '下 · GPIO2'], ['SW6', 'KEY2', '菜单 · GPIO1'], ['SW1', 'KEY3', '上 · GPIO0']]
    .map(([r, net, s], i) => two('SW', r, s, 160 + i * 260, 80, 'v', net, 'GND')),
  desc('SW3、SW6、SW1 是顶边的侧按键。拿在手里时按键边朝上，从左到右是 SW1、SW6、SW3：上、菜单、下。KEY1 = GPIO2 由 R14 外部上拉（见主控图），KEY2、KEY3 用芯片内部上拉。'),
  desc('三个都在 C3 右边（4、5、6 脚），都在 GPIO0～5 里，能把芯片从深睡唤醒。按住 SW3（下）上电会让 GPIO2 变低，影响启动，固件里注明。')
]);
// 备选：TM-2023，只换掉同 id 的那一张图，其余几张照旧
variant('keys', 'jog', 'TM-2023 拨杆版', '按键（TM-2023 侧拨开关）', 860, 225, KEYS_JOG);

// ---------- SCH8：发音（SDM + RC 低通 + NS4150B + 喇叭） ----------
// GPIO21 用 C3 的 Σ-Δ 调制器（SDM）出一串脉冲，R17 / C27 滤成模拟音频（约 16kHz 截止），经 C28 + R16 进 INP；INN 经 C29 + R18 交流接地（单端用法）。
// NS4150B 脚位（纳芯威用户手册 V1.0，MSOP8 / SOP8 一样，11-26 按规格书核对过）：1 CTRL（高电平工作、低电平关断）、2 Bypass、3 INP、4 INN、5 VoN、6 VCC、7 GND、8 VoP
// 增益 Av = 300k / Rin（内部反馈电阻 300k），Rin 先取 100k（Av≈3）；Cin 10nF 和 Rin 构成高通，约 160Hz ★ 听了再调
sheet('audio', '发音（NS4150B + 喇叭）', 1000, 345, [
  group(12, 112, 248, 210, 'SDM 低通', 'bl'),
  // INP 支路：GPIO21 → R17 / C27 低通 → C28 隔直 → R16（Rin）→ INP
  port('AUD_PWM', 78, 150, -1, 0), two('R', 'R17', '1k', 140, 150, 'h', 'AUD_PWM', 'AUD_LP', 'a'), wire('AUD_PWM', [78, 150], 'R17.1'),
  two('C', 'C27', '10nF', 220, 210, 'v', 'AUD_LP', 'GND'),
  two('C', 'C28', '10nF', 280, 150, 'h', 'AUD_LP', 'AMP_CP', 'a'), two('R', 'R16', '100k', 370, 150, 'h', 'AMP_CP', 'AMP_INP', 'a'),
  wire('AUD_LP', 'R17.2', [220, 150], 'C28.1'), wire('AUD_LP', [220, 150], 'C27.1'), wire('AMP_CP', 'C28.2', 'R16.1'),
  ic('U6', 'NS4150B（MSOP-8）', 520, 100, 150, [['4', 'INN', 'AMP_INN'], ['3', 'INP', 'AMP_INP'], ['1', 'CTRL', 'AMP_EN'], ['7', 'GND', 'GND'], ['2', 'Bypass', 'AMP_BYP']],
    [['6', 'VCC', 'VSYS'], ['8', 'VoP', 'SPK_P'], ['5', 'VoN', 'SPK_N']], { pitch: 30 }),
  wire('AMP_INP', 'R16.2', 'U6.3'),
  // INN 支路：INN → R18（Rin）→ C29 → 地（往上走，不和 INP、CTRL 交叉）
  two('R', 'R18', '100k', 440, 120, 'h', 'AMP_CN', 'AMP_INN', 'a'), two('C', 'C29', '10nF', 410, 60, 'u', 'AMP_CN', 'GND'),
  wire('AMP_INN', 'U6.4', 'R18.2'), wire('AMP_CN', 'R18.1', 'C29.1'),
  // CTRL：GPIO20，R15 下拉（10k：GPIO20 是 UART0 RX，上电时可能有内部上拉 ★）
  port('AMP_EN', 320, 180, -1, 0), two('R', 'R15', '10k', 345, 250, 'v', 'AMP_EN', 'GND'), wire('AMP_EN', [320, 180], [345, 180], 'U6.1'), wire('AMP_EN', [345, 180], 'R15.1'),
  two('C', 'C32', '1µF ★', 470, 290, 'v', 'AMP_BYP', 'GND'), wire('AMP_BYP', 'U6.2', [470, 240], 'C32.1'),
  group(845, 36, 145, 168, '功放电源去耦', 'bl'),
  port('VSYS', 800, 60, 0, -1), wire('VSYS', [800, 60], [800, 120], 'U6.6'),
  wire('VSYS', [800, 60], [870, 60], [930, 60]), ...rail('VSYS', 60, [['C30', '10µF', 870], ['C31', '1µF', 930]]),
  group(730, 222, 165, 114, '喇叭焊盘', 'br'),
  tp('SPK+', 840, 290, 'SPK_P', '喇叭 +'), tp('SPK−', 760, 290, 'SPK_N', '喇叭 −'),
  wire('SPK_P', 'U6.8', [840, 150], 'SPK+.1'), wire('SPK_N', 'U6.5', [760, 180], 'SPK−.1'),
  desc('GPIO21（AUD_PWM）出 SDM 脉冲，R17 / C27 一阶低通（约 16kHz），C28 + R16 进 INP，INN 经 R18 + C29 交流接地（手册图 6 的单端接法）。增益 Av = 300k / Rin，Rin（R16、R18）先取 100k，Av≈3，音量在固件里按数字幅度调 ★。'),
  desc('CTRL（GPIO20）高电平工作、低电平关断（典型 0.1µA，最大 10µA）；R15 用 10k，压得住上电时可能有的内部上拉 ★，保证上电、深睡时关着；启动约 30ms。'),
  desc('VCC 接 VSYS（电池 3.0～4.2V），C31 1µF 贴 6 脚、C30 10µF 在旁边；C32 是 Bypass 脚的旁路电容，容值按典型应用图核对 ★。VoP / VoN 是无滤波 D 类输出（约 400kHz），直接接喇叭焊盘，两根线并排、尽量短，必要时加磁珠。')
]);

// ---------- 几何与绘制 ----------
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
const tw = s => [...String(s)].reduce((a, c) => a + (c.charCodeAt(0) > 255 ? 10 : 5.9), 0);
const ROT = { v: 0, u: 180, h: -90, hr: 90 };
const rot = (deg, px, py) => { const a = deg * Math.PI / 180, c = Math.round(Math.cos(a)), s = Math.round(Math.sin(a)); return [px * c - py * s, px * s + py * c]; };
const isDiode = t => t === 'D' || t === 'SD' || t === 'TVS';
// 说明文字按宽度换行：英文、数字连在一起不断开，汉字和标点可以断
function wrap(text, maxW, fs) {
  const k = fs / 10, toks = String(text).match(/[A-Za-z0-9_.#\-/+%()µΩ±≈~×÷=']+|\s+|./gu) || [];
  const lines = [];
  let cur = '', w = 0;
  toks.forEach(t => {
    const tw2 = tw(t) * k;
    if (w + tw2 > maxW && cur.trim() && !/^[，。、；：！？）」』%,.;:!?)]/.test(t)) { lines.push(cur.trimEnd()); cur = /^\s+$/.test(t) ? '' : t; w = /^\s+$/.test(t) ? 0 : tw2; }
    else { cur += t; w += tw2; }
  });
  if (cur.trim()) lines.push(cur.trimEnd());
  return lines;
}

const SYM = {
  R: '<line x1="0" y1="-30" x2="0" y2="-14"/><rect class="bd" x="-5" y="-14" width="10" height="28"/><line x1="0" y1="14" x2="0" y2="30"/>',
  C: '<line x1="0" y1="-30" x2="0" y2="-4"/><line x1="-10" y1="-4" x2="10" y2="-4" class="th"/><line x1="-10" y1="4" x2="10" y2="4" class="th"/><line x1="0" y1="4" x2="0" y2="30"/>',
  L: '<line x1="0" y1="-30" x2="0" y2="-16"/><path d="M0,-16 a4,4 0 0 1 0,8 a4,4 0 0 1 0,8 a4,4 0 0 1 0,8 a4,4 0 0 1 0,8"/><line x1="0" y1="16" x2="0" y2="30"/>',
  SD: '<line x1="0" y1="-30" x2="0" y2="-8"/><path class="fl" d="M-8,-8 L8,-8 L0,6 Z"/><path d="M-11,3 L-11,6 L11,6 L11,9" class="th"/><line x1="0" y1="6" x2="0" y2="30"/>',
  TVS: '<line x1="0" y1="-30" x2="0" y2="-8"/><path class="fl" d="M-8,-8 L8,-8 L0,6 Z"/><path d="M-11,9 L-8,6 L8,6 L11,3" class="th"/><line x1="0" y1="6" x2="0" y2="30"/>',
  SW: '<line x1="0" y1="-30" x2="0" y2="-10"/><circle class="pt0" cx="0" cy="-10" r="2"/><circle class="pt0" cx="0" cy="10" r="2"/><line x1="0" y1="10" x2="0" y2="30"/><line x1="-9" y1="-12" x2="-9" y2="12" class="th"/><line x1="-9" y1="0" x2="-15" y2="0"/>',
  D: '<line x1="0" y1="-30" x2="0" y2="-8"/><path class="fl" d="M-8,-8 L8,-8 L0,6 Z"/><line x1="-9" y1="6" x2="9" y2="6" class="th"/><line x1="0" y1="6" x2="0" y2="30"/>',
  BZ: '<line x1="0" y1="-30" x2="0" y2="-11"/><circle class="bd" cx="0" cy="0" r="11"/><path d="M-5,3 a5,5 0 0 1 10,0"/><text class="pm" x="-9" y="-13">+</text><line x1="0" y1="11" x2="0" y2="30"/>',
  XTAL: '<line x1="0" y1="-30" x2="0" y2="-10"/><line x1="-8" y1="-10" x2="8" y2="-10" class="th"/><rect class="bd" x="-6" y="-6" width="12" height="12"/><line x1="-8" y1="10" x2="8" y2="10" class="th"/><line x1="0" y1="10" x2="0" y2="30"/>'
};

// 器件、网络、导线问题：每画一套图（主版本、各备选版本）重新开一份
let parts = {}, nets = {}, problems = [];
const conn = (net, ref, p, sheetId) => { if (net !== NC) (nets[net] = nets[net] || []).push({ ref, pin: p, sheet: sheetId }); };

function netSym(x, y, dx, dy, net, vert) {
  if (net === NC) return `<g class="ncx"><line x1="${x - 4}" y1="${y - 4}" x2="${x + 4}" y2="${y + 4}"/><line x1="${x - 4}" y1="${y + 4}" x2="${x + 4}" y2="${y - 4}"/></g>`;
  const d = `data-net="${esc(net)}"`;
  if (vert && dy && net !== 'GND' && !POWER.has(net)) {
    const w = tw(net) + 8, h = 13, ry = dy > 0 ? y : y - w;
    return `<g class="nl sig" ${d}><rect class="tag" x="${x - h / 2}" y="${ry}" width="${h}" height="${w}" rx="2"/><text transform="translate(${x + 3.4} ${ry + w / 2}) rotate(-90)" text-anchor="middle">${esc(net)}</text></g>`;
  }
  if (net === 'GND') {
    const ex = x + dx * 6, ey = y + dy * 6, px = dy, py = dx;
    const bar = (o, l) => `<line x1="${ex + dx * o - px * l}" y1="${ey + dy * o - py * l}" x2="${ex + dx * o + px * l}" y2="${ey + dy * o + py * l}"/>`;
    return `<g class="nl gnd" ${d}><line x1="${x}" y1="${y}" x2="${ex}" y2="${ey}"/>${bar(0, 8)}${bar(3, 5)}${bar(6, 2)}</g>`;
  }
  if (POWER.has(net)) {
    const ex = x + dx * 8, ey = y + dy * 8, px = dy, py = dx;
    const tx = dx ? ex + dx * 4 : ex, ty = dy ? ey + dy * (dy > 0 ? 12 : 4) : ey + 3.5;
    const anchor = dx > 0 ? 'start' : dx < 0 ? 'end' : 'middle';
    return `<g class="nl pw" ${d}><line x1="${x}" y1="${y}" x2="${ex}" y2="${ey}"/><line x1="${ex - px * 7}" y1="${ey - py * 7}" x2="${ex + px * 7}" y2="${ey + py * 7}"/><text x="${tx}" y="${ty}" text-anchor="${anchor}">${esc(net)}</text></g>`;
  }
  const w = tw(net) + 8, h = 13;
  let rx, ry;
  if (dx) { rx = dx > 0 ? x : x - w; ry = y - h / 2; } else { rx = x - w / 2; ry = dy > 0 ? y : y - h; }
  return `<g class="nl sig" ${d}><rect class="tag" x="${rx}" y="${ry}" width="${w}" height="${h}" rx="2"/><text x="${rx + w / 2}" y="${ry + 9.6}" text-anchor="middle">${esc(net)}</text></g>`;
}

function buildSheet(sh, idx, total) {
  const T = {}, partSvg = [], extra = [], groups = [], descs = [];
  const addT = (ref, key, x, y, dx, dy, net) => { T[ref + '.' + key] = { x, y, dx, dy, net }; };
  sh.items.forEach(it => {
    if (it.k === 'note') { extra.push(`<text class="nt" x="${it.x}" y="${it.y}">${esc(it.text)}</text>`); return; }
    if (it.k === 'desc') { descs.push(it.text); return; }
    if (it.k === 'group') {
      const lw = tw(it.label) * 1.05 + 14, right = /r$/.test(it.pos), bottom = /^b/.test(it.pos);
      const lx = right ? it.x + it.w - lw - 6 : it.x + 6, ly = bottom ? it.y + it.h - 20 : it.y + 5;
      groups.push(`<g class="grp"><rect class="gb" x="${it.x}" y="${it.y}" width="${it.w}" height="${it.h}" rx="8"/>`
        + `<rect class="gt" x="${lx}" y="${ly}" width="${lw}" height="15" rx="7.5"/><text class="gl" x="${lx + lw / 2}" y="${ly + 11}" text-anchor="middle">${esc(it.label)}</text></g>`);
      return;
    }
    if (it.k === 'port' || it.k === 'wire') return;
    if (parts[it.ref]) problems.push(`${sh.title}：位号 ${it.ref} 重复`);
    const rec = parts[it.ref] = { ref: it.ref, val: it.val, sheet: sh.id, pins: [] };
    let g = '';
    if (it.k === 'two') {
      g = `<g transform="translate(${it.x} ${it.y}) rotate(${ROT[it.o]})">${SYM[it.t]}</g>`;
      it.n.forEach((net, i) => {
        const [ox, oy] = rot(ROT[it.o], 0, i ? 30 : -30), [dx, dy] = rot(ROT[it.o], 0, i ? 1 : -1);
        const p = isDiode(it.t) ? (i ? 'K' : 'A') : String(i + 1);
        addT(it.ref, p, it.x + ox, it.y + oy, dx, dy, net);
        rec.pins.push({ pin: p, net }); conn(net, it.ref, p, sh.id);
      });
      const vert = it.o === 'v' || it.o === 'u';
      if (vert) g += `<text class="rf" x="${it.x + 13}" y="${it.y - 3}">${it.ref}</text><text class="vl" x="${it.x + 13}" y="${it.y + 9}">${esc(it.val)}</text>`;
      else if (it.lp === 'a' || it.lp === 'b') g += `<text class="rf" x="${it.x}" y="${it.lp === 'a' ? it.y - 13 : it.y + 23}" text-anchor="middle">${it.ref}<tspan class="vl"> ${esc(it.val)}</tspan></text>`;
      else g += `<text class="rf" x="${it.x}" y="${it.y - 13}" text-anchor="middle">${it.ref}</text><text class="vl" x="${it.x}" y="${it.y + 21}" text-anchor="middle">${esc(it.val)}</text>`;
    } else if (it.k === 'tp') {
      g = `<circle class="bd" cx="${it.x}" cy="${it.y + 6}" r="5"/><line x1="${it.x}" y1="${it.y + 1}" x2="${it.x}" y2="${it.y - 14}"/><text class="rf" x="${it.x + 9}" y="${it.y + 14}">${it.ref}</text>`;
      addT(it.ref, '1', it.x, it.y - 14, 0, -1, it.net);
      rec.val = it.val || '焊盘'; rec.pins.push({ pin: '1', net: it.net }); conn(it.net, it.ref, '1', sh.id);
    } else if (it.k === 'ic') {
      const o = it.o, pitch = o.pitch || 20, rows = Math.max(it.L.length, it.R.length), x = it.x, y = it.y, w = it.w;
      const r0 = o.r0 != null ? o.r0 : 20, h = o.h || r0 + (rows - 1) * pitch + 20;
      g = `<rect class="bx" x="${x}" y="${y}" width="${w}" height="${h}" rx="2"/>`;
      const side = (list, left) => list.forEach((e, i) => {
        if (!e) return;
        const [num, name, net] = e;
        const py = y + r0 + i * pitch, x0 = left ? x : x + w, x1 = left ? x - 22 : x + w + 22;
        g += `<line class="stub" x1="${x0}" y1="${py}" x2="${x1}" y2="${py}"${net !== NC ? ` data-net="${esc(net)}"` : ''}/>`;
        g += `<text class="pn" x="${left ? x - 4 : x + w + 4}" y="${py - 3}" text-anchor="${left ? 'end' : 'start'}">${esc(num)}</text>`;
        if (name) g += `<text class="pm" x="${left ? x + 5 : x + w - 5}" y="${py + 3.5}" text-anchor="${left ? 'start' : 'end'}">${esc(name)}</text>`;
        addT(it.ref, num, x1, py, left ? -1 : 1, 0, net);
        rec.pins.push({ pin: num, name, net }); conn(net, it.ref, num, sh.id);
      });
      side(it.L, true); side(it.R, false);
      const vside = (list, up) => (list || []).forEach(([num, name, net, off]) => {
        const px = x + off, y0 = up ? y : y + h, y1 = up ? y - 22 : y + h + 22;
        g += `<line class="stub" x1="${px}" y1="${y0}" x2="${px}" y2="${y1}"${net !== NC ? ` data-net="${esc(net)}"` : ''}/>`;
        g += `<text class="pn" x="${px - 3}" y="${up ? y - 4 : y + h + 4}" text-anchor="${up ? 'start' : 'end'}" transform="rotate(-90 ${px - 3} ${up ? y - 4 : y + h + 4})">${esc(num)}</text>`;
        if (name) g += `<text class="pm" x="${px + 3.5}" y="${up ? y + 5 : y + h - 5}" text-anchor="${up ? 'end' : 'start'}" transform="rotate(-90 ${px + 3.5} ${up ? y + 5 : y + h - 5})">${esc(name)}</text>`;
        addT(it.ref, num, px, y1, 0, up ? -1 : 1, net); T[it.ref + '.' + num].vert = true;
        rec.pins.push({ pin: num, name, net }); conn(net, it.ref, num, sh.id);
      });
      vside(o.T, true); vside(o.B, false);
      g += `<text class="rf" x="${o.rx != null ? o.rx : x}" y="${o.ry != null ? o.ry : y - 6}">${it.ref}</text>` + (o.vx != null
        ? `<text class="vl" x="${o.vx}" y="${o.vy}">${esc(it.val)}</text>`
        : `<text class="vl" x="${x}" y="${y + h + (o.B ? 36 : 13)}">${esc(it.val)}</text>`);
    }
    partSvg.push(`<g class="pt" data-ref="${it.ref}">${g}</g>`);
  });

  const segs = [], wired = new Set();
  const pt = (p, net) => {
    if (Array.isArray(p)) return p;
    const t = T[p];
    if (!t) { problems.push(`${sh.title}：找不到端点 ${p}`); return [0, 0]; }
    if (t.net !== net) problems.push(`${sh.title}：${p} 是 ${t.net}，导线标的是 ${net}`);
    wired.add(p); return [t.x, t.y];
  };
  let wireSvg = '';
  sh.items.filter(it => it.k === 'wire').forEach(it => {
    const P = it.pts.map(p => pt(p, it.net));
    const path = [P[0]];
    for (let i = 1; i < P.length; i++) {
      const [ax, ay] = path[path.length - 1], [bx, by] = P[i];
      if (ax !== bx && ay !== by) path.push([bx, ay]);
      path.push([bx, by]);
    }
    for (let i = 1; i < path.length; i++) segs.push([...path[i - 1], ...path[i]]);
    wireSvg += `<polyline class="wr" data-net="${esc(it.net)}" points="${path.map(p => p.join(',')).join(' ')}"/>`;
  });
  let labSvg = '';
  Object.entries(T).forEach(([k, t]) => { if (!wired.has(k)) labSvg += netSym(t.x, t.y, t.dx, t.dy, t.net, t.vert); });
  sh.items.filter(it => it.k === 'port').forEach(it => { labSvg += netSym(it.x, it.y, it.dx, it.dy, it.net); });
  const onSeg = (x, y, s) => (s[0] === s[2] && x === s[0] && y > Math.min(s[1], s[3]) && y < Math.max(s[1], s[3])) || (s[1] === s[3] && y === s[1] && x > Math.min(s[0], s[2]) && x < Math.max(s[0], s[2]));
  const termAt = (x, y) => [...wired].some(k => T[k].x === x && T[k].y === y);
  const seen = new Set(); let dots = '';
  segs.forEach(s => [[s[0], s[1]], [s[2], s[3]]].forEach(([x, y]) => {
    const key = x + ',' + y; if (seen.has(key)) return; seen.add(key);
    const n = segs.filter(q => (q[0] === x && q[1] === y) || (q[2] === x && q[3] === y)).length + segs.filter(q => onSeg(x, y, q)).length * 2 + (termAt(x, y) ? 1 : 0);
    if (n >= 3) dots += `<circle class="dot" cx="${x}" cy="${y}" r="2.6"/>`;
  }));

  // 图下的说明：自动换行；最下面一条是图框的标题栏
  const W = sh.w, FS = 11, LH = 17, M = 24;
  let y = sh.h + 14, descSvg = '';
  if (descs.length) {
    descSvg += `<line class="sep" x1="${M}" y1="${sh.h}" x2="${W - M}" y2="${sh.h}"/><text class="dh" x="${M}" y="${y + 6}">说明</text>`;
    y += 14;
    descs.forEach(t => {
      wrap(t, W - M * 2 - 14, FS).forEach((l, i) => {
        y += LH;
        descSvg += (i ? '' : `<circle class="bu" cx="${M + 3}" cy="${y - 4}" r="1.8"/>`) + `<text class="nt d" x="${M + 12}" y="${y}">${esc(l)}</text>`;
      });
      y += 4;
    });
  }
  const TB_H = 34, H = y + 16 + TB_H + 10;
  const tbW = Math.min(W - 2 * 8, Math.max(320, tw(sh.title) * 1.25 + 210)), tbX = W - 8 - tbW, tbY = H - 8 - TB_H;
  const title = `<g class="tb"><rect class="tbb" x="${tbX}" y="${tbY}" width="${tbW}" height="${TB_H}"/>`
    + `<line class="tbl" x1="${tbX + tbW - 70}" y1="${tbY}" x2="${tbX + tbW - 70}" y2="${tbY + TB_H}"/>`
    + `<text class="tbt" x="${tbX + 10}" y="${tbY + 14}">${esc(sh.title)}</text><text class="tbp" x="${tbX + 10}" y="${tbY + 27}">${esc(sh.project || PROJECT)}</text>`
    + `<text class="tbn" x="${tbX + tbW - 35}" y="${tbY + 15}" text-anchor="middle">SCH ${idx + 1}</text><text class="tbp" x="${tbX + tbW - 35}" y="${tbY + 27}" text-anchor="middle">共 ${total} 张</text></g>`;
  const frame = `<rect class="fr" x="4" y="4" width="${W - 8}" height="${H - 8}" rx="6"/>`;
  return `<svg class="gen" viewBox="0 0 ${W} ${H}" style="min-width:${Math.round(W * 0.75)}px" role="img" aria-label="${esc(sh.title)}原理图">${frame}${groups.join('')}<g class="wires">${wireSvg}</g>${partSvg.join('')}${labSvg}${dots}${extra.join('')}${descSvg}${title}</svg>`;
}

// 画一整套图，返回 SVG 和这一套的器件、网络
function buildSet(list) {
  parts = {}; nets = {}; problems = [];
  const out = list.map((sh, i) => buildSheet(sh, i, list.length));
  return { svgs: out, parts, nets, problems };
}

// 连通检查：只有一端的网络、和 BOM 表格里位号的出入
function checkSet(s, mdRefs) {
  const single = Object.entries(s.nets).filter(([, l]) => l.length < 2).map(([n]) => n);
  const drawn = new Set(Object.keys(s.parts));
  const missing = mdRefs.filter(r => !drawn.has(r));
  const extra = [...drawn].filter(r => !mdRefs.includes(r));
  return { parts: drawn.size, nets: Object.keys(s.nets).length, single, missing, extra, problems: s.problems };
}

const main = buildSet(sheets);
const { svgs } = main;

// 备选版本：把主版本里同 id 的图换掉，整套重画一遍做连通检查，只留换掉的那张图的 SVG
const before = Object.keys(main.parts);
const alts = variants.map(v => {
  const idx = sheets.findIndex(s => s.id === v.id);
  const set = buildSet(sheets.map((s, i) => (i === idx ? v.sh : s))), after = Object.keys(set.parts);
  return { id: v.id, key: v.key, name: v.name, title: v.sh.title, idx, svg: set.svgs[idx], refs: after,
    removed: before.filter(r => !after.includes(r)), added: after.filter(r => !before.includes(r)),
    changed: after.filter(r => before.includes(r) && main.parts[r].val !== set.parts[r].val),     // 位号一样、换了器件（拨杆版的 SW1）
    check: () => checkSet(set, after) };
});
parts = main.parts; nets = main.nets; problems = main.problems;
const check = mdRefs => checkSet(main, mdRefs);

module.exports = { sheets, svgs, nets, parts, check, variants: alts };
