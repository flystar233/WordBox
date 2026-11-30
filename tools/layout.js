// 单词机 PCB 布局草图：node tools/layout.js → docs/layout.svg
// 器件位置读 data/eda/placement.json，是嘉立创 EDA 导出的实际布局（tools/eda_import.py 从坐标文件和 PCB PDF 生成）：
//   位置、角度取坐标文件；器件外框、定位孔、电池和喇叭焊盘取 PDF。EDA 改了以后重新导出、跑一遍 eda_import.py 就同步
// 坐标单位 mm，原点在板子左下角，y 朝上；看的是元件面（PCB 背面，屏贴在另一面）
// 拿在手里用的时候（屏朝自己、按键边朝上）：等于把这张图左右翻过来，上下不变
const fs = require('fs');
const path = require('path');

// 两个版本（三按键版是主版本）：三按键版读 placement.json → docs/layout.svg；TM-2023 拨杆版读 placement_jog.json → docs/layout-jog.svg
const VARIANTS = {
  main: { file: 'placement.json', out: 'layout.svg', name: '', note: {},
    top: '顶边：三个侧按键 SW4、SW5、SW2：下、菜单、上（拿在手里时按键边朝上，左右翻过来：从左到右是上、菜单、下）' },
  jog: { file: 'placement_jog.json', out: 'layout-jog.svg', name: 'TM-2023 拨杆版',
    note: { SW1: 'TM-2023 侧拨开关（立创 C318951）：拿在手里左拨 = 上（KEY3）、按下 = 菜单（KEY2）、右拨 = 下（KEY1）；外框含伸出顶边的拨杆', R14: 'GPIO2 上拉 10k（strapping，KEY1）' },
    top: '顶边：右上角是 SW1 侧拨开关 TM-2023，拨杆伸出板边（拿在手里时在上边靠左）：左拨上、按下菜单、右拨下' }
};

function make(key) {
  const V = VARIANTS[key];
  const E = JSON.parse(fs.readFileSync(path.join(__dirname, '..', 'data', 'eda', V.file), 'utf8'));
  const W = E.board.w, H = E.board.h;
  const S = 14, M = 70;        // 1mm = 14px，四周留白
  // 外壳（左端，USB 那一头）：壁厚 1.2mm；屏比板子每端长 0.1mm；内壁离屏 0.2mm
  // USB 舌片：板子在 USB 那一段往左伸出的长度，0 = 不加。插口离外壳外表面要 ≤ 0.45mm 线才插得到底
  // （母座壳深 6.20，插头金属壳露出胶壳约 6.65，插到底时胶壳离母座口约 0.45；提醒条项目 11-09 算过）
  const CASE = { wall: 1.2, gap: 0.2, screenOver: (56.2 - W) / 2, tongue: 0, pocket: 0.3 };

  // 每个器件干什么（位号按嘉立创 EDA）
  const NOTE = {
    USB0: 'USB-C 16P 母座，前沿伸出左板边，固定脚是插件', D1: 'USBLC6-2SC6：USB D+/D− 静电保护', D3: 'SMF5.0A：+5V 浪涌（TVS）',
    C35: '+5V 10µF', C34: '+5V 1µF', R1: 'CC 下拉 5.1k', R2: 'CC 下拉 5.1k', LED1: '充电灯（侧发光，出光面朝左端面）', R7: 'LED 限流 2k',
    'BT−': '电池 −（插件长圆孔，焊电池线）', 'BT+': '电池 +（插件长圆孔，焊电池线）',
    BOOT: 'BOOT 调试键：GPIO9 接地；按住 BOOT 再按 RESET 进下载模式。在电池外面，拆后盖按',
    RESET: 'RESET 调试键：EN 接地，松开后重启。在电池外面，拆后盖按', R12: 'EN 上拉 10k', R13: 'BOOT（GPIO9）上拉 10k',
    U1: 'SGM4056 充电（TDFN，要热风焊）', C3: '充电输入 1µF', C4: '电池端 1µF', R4: '充电电流 33k（和 R5 串联，合计 84k，约 138mA）',
    R5: '充电电流 51k（和 R4 串联）', R6: '截止电流 1M（约 9.4mA）', D2: 'RB168MM-40TR 低漏电肖特基：+5V → VSYS（备选 RB168MM-60TR、SM4007PL）', Q1: 'AO3401A：BAT → VSYS（电源路径）',
    R3: 'Q1 栅极下拉 10k', U2: 'HE9073A33M5R：VSYS → 3V3', C1: 'LDO 输入 10µF', C2: 'LDO 输出 10µF',
    U4: 'W25Q128JVSIQ 16MB Flash（SOP-8 208mil，最高约 2.16mm，电池下面最高的器件；可换 GD25Q128ESIGR）', C14: 'Flash 去耦 0.1µF',
    C20: 'VDD3P3_CPU（17 脚）0.1µF', C13: 'VDD_SPI（18 脚，外挂 Flash 电源）1µF',
    U3: 'ESP32-C3（不带 Flash），1 脚在右下角（白点）', X1: '40MHz ±10ppm CL 12pF 晶振', C17: '晶振负载 18pF C0G', C15: '晶振负载 18pF C0G',
    L1: 'XTAL_P 串联 24nH ★（C3 不需要就贴 0Ω）', C22: 'VDDA（31、32 脚）0.1µF', C18: 'VDD3P3 10µF', C19: 'VDD3P3（2、3 脚）0.1µF',
    C23: 'EN 1µF', C5: 'VBAT_ADC 100nF（GPIO3）', C21: 'VDD3P3_RTC（11 脚）0.1µF', R14: 'GPIO2 上拉 10k（strapping）',
    R8: 'VBAT 分压 1M', R9: 'VBAT 分压 1M', C25: 'π 匹配 C 1.2pF ★ 调', L2: 'π 匹配 L 2.7nH ★ 调', C24: 'π 匹配 C 1.2pF ★ 调',
    U5: '华新科 RFANT5220110A0T 贴片天线（5.2 × 2.0）', FPC2: '屏 FPC 座 GT-F0508SR10-24S0101（贴屏面，高 1.0，开口朝右板边）',
    C10: '屏 VGL（24 脚）1µF / 50V', C9: '屏 VNV（22 脚）1µF', C8: '屏 AVDD（21 脚）1µF', C7: '屏 V1V（20 脚）1µF', C6: '屏 VGH（18 脚）1µF / 50V',
    C11: '屏 VCI（16 脚）1µF', C12: '屏 IOVCC（15 脚）1µF', C26: '屏 VCC(I-O)（5 脚）1µF',
    U6: 'NS4150B 功放（MSOP-8）', C28: '功放 INP 隔直 10nF', R16: '功放 INP 输入电阻 100k', C29: '功放 INN 交流接地 10nF', R15: '功放 INN 输入电阻 100k',
    C32: '功放 Bypass（2 脚）1µF', C30: '功放电源 VSYS 10µF', C31: '功放电源 VSYS 1µF', R17: '音频 SDM 低通 1k', C27: '音频 SDM 低通 10nF',
    R18: '功放 CTRL（GPIO20）下拉 10k', 'SPK−': '喇叭 −（插件长圆孔，焊喇叭线）', 'SPK+': '喇叭 +（插件长圆孔，焊喇叭线）',
    Q2: 'AO3401A 屏电源开关', R10: 'Q2 栅极串联 10k', R11: 'GPIO8 上拉 1M（strapping + Q2 栅极上拉）', C16: 'Q2 软启动 10nF',
    SW4: '侧按键"下"（GPIO2）★ 按位置对应，EDA 里核对网络', SW5: '侧按键"菜单"（GPIO1）★', SW2: '侧按键"上"（GPIO0）★'
  };
  const catOf = ref => /^(USB|FPC)/.test(ref) ? 'conn' : ref === 'U5' ? 'ant' : /^(U|Q)\d/.test(ref) ? 'ic' : /^D\d/.test(ref) ? 'dio'
    : /^X\d/.test(ref) ? 'xtal' : /^LED/.test(ref) ? 'led' : /^(SW|BOOT|RESET)/.test(ref) ? 'sw' : /^(BT|SPK)/.test(ref) ? 'pad' : 'pas';

  // [位号, 封装, 中心 x, 中心 y, 角度, 类别, 说明, 面, 外框 [x0, y0, x1, y1]]
  const P = [
    ...E.parts.map(p => [p.ref, p.footprint, p.x, p.y, p.rot, catOf(p.ref), V.note[p.ref] || NOTE[p.ref] || p.device, p.side, p.box, p.device]),
    ...E.pads.map(q => [q.ref, `插件长圆孔 ${q.w} × ${q.h}`, q.x, q.y, 0, 'pad', NOTE[q.ref] || '', 'T', [q.x - q.w / 2, q.y - q.h / 2, q.x + q.w / 2, q.y + q.h / 2], '焊盘'])
  ];
  // 定位孔（非金属化）：[名字, x, y]；H1 在上（按键那边），H2 在下
  const HOLES = E.holes.map((h, i) => ['H' + (i + 1), h.x, h.y]);
  const HOLE_D = E.holes[0] ? E.holes[0].d : 2.2;     // 孔径（EDA 实际值；PDF 里的 ø2.6 是孔外的丝印圈）
  const HOLE_K = 3.6;                                  // 禁布圈 ø3.6：所有层不铺铜、不走线、不放器件，后盖定位柱的台阶压在这圈上

  // 区域（EDA 里没有，按外壳和厚度方案画）：[文字, x0, y0, x1, y1, 样式]
  const fpc = P.find(p => p[0] === 'FPC2');
  const BATT = [7.5, 1.0, 37.5, 26.0];                 // 402530（30 × 25）：左边让开 USB 座（高 3.2，外框到 x 7.01），右边到 RESET、SW2 之前
  const SPK = [44.8, 8.0, 53.8, 24.0];                 // 喇叭 9 × 16 × 4.5，粘在后盖内侧
  const Z = [
    ['电池投影 402530（粘在后盖内侧；下面最高是 Flash 约 2.16mm）', ...BATT, 'batt'],
    ['喇叭 9×16×4.5（粘在后盖内侧，底下离板约 1.96）★', ...SPK, 'spk'],
    ['屏 FPC（贴屏面，夹在屏和 PCB 之间）', fpc[8][2] - 1.0, fpc[3] - 6.25, W, fpc[3] + 6.25, 'fpcB'],
    ['天线净空（按顶层铜皮估）', 46.5, 0.0, W, 5.0, 'keep']
  ];

  const COLOR = {
    conn: ['#e9d8b4', '#8a6a2a'], ic: ['#2b2b2b', '#111'], dio: ['#3a3a3a', '#111'], pas: ['#c9b48a', '#6b5a35'],
    xtal: ['#b8bec4', '#5c6670'], ant: ['#f2f2f2', '#c0392b'], pad: ['#e8c45a', '#9a7a1a'], led: ['#e0524a', '#8a1d16'], sw: ['#9aa3ab', '#4b545c']
  };
  const OVER = Math.max(0, ...P.map(p => p[8][3] - H));          // 伸出顶边最多的（拨杆版的拨杆约 4.2mm）
  const T0 = 30 + Math.round(OVER * S);                          // 顶上多留一点，放顶边说明（侧按键、拨杆伸出板边）
  const X = x => +(M + x * S).toFixed(1), Y = y => +(M + T0 + (H - y) * S).toFixed(1);
  const esc = s => String(s).replace(/&/g, '&amp;').replace(/</g, '&lt;');

  // ── 检查（EDA 自己的 DRC 管焊盘间距，这里只查跟外壳、厚度有关的）──
  // 1. 定位孔禁布圈里不能有器件；2. 电池下面不能有高于 2.46mm（Flash 2.16 + 间隙 0.3）的器件；
  // 3. 喇叭下面（离板约 1.96）不能有高于 1.9mm 的器件；4. 只有 USB 座和侧按键可以伸出板边
  // 侧按键 EVQPUC02K 的外框含两端焊盘，本体只有中间 4.7mm 宽，查喇叭时按本体算；TM-2023 按外框算
  const TALL = { USB0: 3.2, BOOT: 2.0, RESET: 2.0, SW2: 1.65, SW4: 1.65, SW5: 1.65, D1: 1.45, U2: 1.45, FPC2: 0 };   // 高于 1.4mm 的器件（FPC2 在贴屏面，不算）
  const body = p => /^SW\d$/.test(p[0]) && /EVQ/.test(p[9]) ? [p[2] - 2.35, p[8][1], p[2] + 2.35, p[8][3]] : p[8];
  const hit = (a, b) => a[0] < b[2] && b[0] < a[2] && a[1] < b[3] && b[1] < a[3];
  const clash = [];
  for (const [h, hx, hy] of HOLES) {
    const r = HOLE_K / 2;
    for (const p of P) { const b = p[8]; const cx = Math.max(b[0], Math.min(hx, b[2])), cy = Math.max(b[1], Math.min(hy, b[3])); if (Math.hypot(cx - hx, cy - hy) < r) clash.push(`${h}×${p[0]}`); }
    if (hit([hx - r, hy - r, hx + r, hy + r], BATT)) clash.push(h + ' 在电池下面');
  }
  for (const p of P) {
    const b = p[8], tall = TALL[p[0]] || 0;
    if (p[7] === 'T' && tall > 2.46 && hit(b, BATT)) clash.push(p[0] + ' 太高，在电池下面');
    if (p[7] === 'T' && tall > 1.9 && hit(body(p), SPK)) clash.push(p[0] + ' 太高，在喇叭下面');
    if (!/^(USB0|SW\d)$/.test(p[0]) && (b[0] < 0 || b[1] < 0 || b[2] > W || b[3] > H)) clash.push(p[0] + ' 出板');
  }

  // ── 画图 ──
  const notes = [
    `器件位置和外框取自嘉立创 EDA 导出（${E.source.xlsx}、${E.source.pdf}，${E.source.imported} 导入）；定位孔、电池和喇叭焊盘取自 PDF 顶层`,
    '电池、喇叭、FPC、天线净空这几块 EDA 里没有，按外壳和厚度方案画；走线看 EDA，这张图不画',
    `白点是 U3 的 1 脚；H1、H2 是定位孔（ø${HOLE_D}，虚线圈是 ø${HOLE_K} 禁布区）；虚线框是贴屏面的 FPC2；鼠标停在器件上看型号和说明；★ 是待核对的`
  ];
  const VW = W * S + 2 * M + 300, VH = H * S + 2 * M + T0 + 100 + notes.length * 20;
  const o = [];
  o.push(`<rect x="0" y="0" width="${VW}" height="${VH}" fill="#fafaf7"/>`);
  o.push(`<text x="${M}" y="34" class="t">单词机 PCB 布局 v0.4${V.name ? ' · ' + V.name : ''}（嘉立创 EDA 实际坐标）· ${W} × ${H}mm · 看元件面</text>`);
  o.push(`<rect x="${X(0)}" y="${Y(H)}" width="${W * S}" height="${H * S}" rx="${E.board.r * S}" fill="#2f6b45" stroke="#1d4730" stroke-width="2"/>`);
  const zone = ([s, x0, y0, x1, y1, k]) => {
    const st = {
      keep: 'fill="url(#hatch)" stroke="#c0392b" stroke-dasharray="6 4"',
      batt: 'fill="#4a90d9" fill-opacity=".14" stroke="#4a90d9" stroke-dasharray="9 4" stroke-width="1.6"',
      fpcB: 'fill="#d9a441" fill-opacity=".12" stroke="#b07d1a" stroke-dasharray="2 3"',
      spk: 'fill="#6d4c41" fill-opacity=".16" stroke="#6d4c41" stroke-dasharray="6 3" stroke-width="1.4"'
    }[k];
    o.push(`<rect x="${X(x0)}" y="${Y(y1)}" width="${+((x1 - x0) * S).toFixed(1)}" height="${+((y1 - y0) * S).toFixed(1)}" ${k === 'spk' ? 'rx="8" ' : ''}${st}/>`);
    // 喇叭、FPC 两块在右端叠在一起，说明写到板子右边外面，用短线指过去
    const [tx, ty] = { keep: [X(x0) + 3, Y(y1) - 5], batt: [X(x0) + 6, Y(y0) - 6], fpcB: [X(W) + 14, Y(y0) - 4], spk: [X(W) + 14, Y(y1) + 4] }[k];
    if (k === 'spk' || k === 'fpcB') o.push(`<line x1="${X(x1) - 6}" y1="${ty - 4}" x2="${tx - 3}" y2="${ty - 4}" stroke="#6d4c41" stroke-width=".8" stroke-dasharray="2 2"/>`);
    o.push(`<text x="${tx}" y="${ty}" class="z">${esc(s)}</text>`);
  };
  Z.filter(z => z[5] !== 'keep').forEach(zone);
  const rect = (x0, y0, x1, y1, attr) => `<rect x="${X(x0)}" y="${Y(y1)}" width="${+((x1 - x0) * S).toFixed(1)}" height="${+((y1 - y0) * S).toFixed(1)}" ${attr}/>`;
  // 贴屏面的器件（FPC2）先画、画成虚线框，元件面的画在上面
  const order = P.map((_, i) => i).sort((a, b) => (P[a][7] === 'B' ? 0 : 1) - (P[b][7] === 'B' ? 0 : 1));
  for (const i of order) {
    const [ref, fp, x, y, rot, k, note, side, b, dev] = P[i];
    const [f, s] = COLOR[k];
    const tip = `<title>${esc(`${ref}（${dev}，${fp}${rot ? `，${rot}°` : ''}${side === 'B' ? '，在贴屏那面' : ''}）：${note}`)}</title>`;
    if (side === 'B') {
      o.push(`<g>${tip}${rect(b[0], b[1], b[2], b[3], `rx="2" fill="${f}" fill-opacity=".18" stroke="${s}" stroke-width="1.4" stroke-dasharray="5 3"`)}`
        + `<text x="${X(b[0]) - 4}" y="${Y(b[1]) + 12}" class="r" text-anchor="end">${esc(ref)}（贴屏面）</text></g>`);
      continue;
    }
    const small = (b[2] - b[0]) * S < 26 && (b[3] - b[1]) * S < 26;
    o.push(`<g>${tip}${rect(b[0], b[1], b[2], b[3], `rx="${k === 'pad' ? 8 : 1.5}" fill="${f}" fill-opacity="${k === 'pad' ? 1 : 0.85}" stroke="${s}"`)}`
      + `<text x="${X(x)}" y="${Y(y) + 3}" class="${k === 'ic' || k === 'dio' ? 'rw' : small ? 'rs' : 'r'}" text-anchor="middle">${esc(ref)}</text></g>`);
  }
  // U3 的 1 脚：嘉立创的 QFN 封装 0° 时 1 脚在左上，U3 转了 180°，在右下
  const u3 = P.find(q => q[0] === 'U3');
  if (u3) {
    const b = u3[8], c = { 0: [b[0], b[3]], 90: [b[0], b[1]], 180: [b[2], b[1]], 270: [b[2], b[3]] }[u3[4]] || [b[2], b[1]];
    o.push(`<circle cx="${X(c[0] + (c[0] === b[0] ? 0.9 : -0.9))}" cy="${Y(c[1] + (c[1] === b[1] ? 0.9 : -0.9))}" r="3" fill="#fff"/>`);
  }
  Z.filter(z => z[5] === 'keep').forEach(zone);
  for (const [h, hx, hy] of HOLES) {
    o.push(`<g><title>${h}：定位孔 ø${HOLE_D}（外面有 ø2.6 丝印圈），禁布圈 ø${HOLE_K}；后盖定位柱插进来</title><circle cx="${X(hx)}" cy="${Y(hy)}" r="${HOLE_K / 2 * S}" fill="none" stroke="#f5e6a8" stroke-dasharray="3 2"/><circle cx="${X(hx)}" cy="${Y(hy)}" r="${HOLE_D / 2 * S}" fill="#fafaf7" stroke="#555"/><text x="${X(hx)}" y="${Y(hy) + 3}" class="rs" text-anchor="middle">${h}</text></g>`);
  }
  // 板边标注
  o.push(OVER > 1 ? `<text x="${X(0)}" y="${Y(H) - 12}" class="e">${esc(V.top)}</text>`               // 拨杆伸出很多：说明靠左写，不压着开关
    : `<text x="${X(W / 2)}" y="${Y(H) - 20}" class="e" text-anchor="middle">${esc(V.top)}</text>`);
  o.push(`<text x="${X(W / 2)}" y="${Y(0) + 22}" class="e" text-anchor="middle">底边：右下角是天线（拿在手里时在左下角），外壳这里不能有金属</text>`);
  o.push(`<text x="${X(W) + 14}" y="${Y(H / 2) + 4}" class="e">屏 FPC 在这端折到屏背面</text>`);
  for (let x = 0; x <= W; x += 10) o.push(`<text x="${X(x)}" y="${Y(0) + 44}" class="s" text-anchor="middle">${x}</text>`);
  for (let y = 0; y <= H; y += 9) o.push(`<text x="${X(0) - 30}" y="${Y(y) + 4}" class="s">${y}</text>`);
  notes.forEach((s, i) => o.push(`<text x="${M}" y="${Y(0) + 70 + i * 20}" class="n">${esc(s)}</text>`));

  const svg = `<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 ${VW} ${VH}" font-family="Microsoft YaHei, PingFang SC, sans-serif">
  <defs><pattern id="hatch" width="8" height="8" patternUnits="userSpaceOnUse" patternTransform="rotate(45)"><line x1="0" y1="0" x2="0" y2="8" stroke="#c0392b" stroke-opacity=".35" stroke-width="3"/></pattern></defs>
  <style>.t{font-size:18px;font-weight:600;fill:#222}.r{font-size:8px;fill:#222}.rs{font-size:6.5px;fill:#222}.rw{font-size:9px;fill:#fff}.z{font-size:10px;fill:#123}.e{font-size:12px;fill:#444}.s{font-size:10px;fill:#888}.n{font-size:12px;fill:#333}</style>
  ${o.join('\n')}
  </svg>`;
  fs.mkdirSync(path.join(__dirname, '..', 'docs'), { recursive: true });
  fs.writeFileSync(path.join(__dirname, '..', 'docs', V.out), svg);
  // USB-C 插口离外壳外表面多深，决定外壳口怎么开（座子前沿 = USB0 外框左沿）
  const usbP = P.find(p => p[0] === 'USB0');
  const usbFront = +(-usbP[8][0]).toFixed(2);
  const usbRecess = +(CASE.screenOver + CASE.gap + CASE.wall - usbFront - CASE.tongue).toFixed(2);
  const usbAdvice = usbRecess <= 0.45
    ? `插口离外壳外表面 ${usbRecess}mm（≤ 0.45），能插到底：滑入式装配，完整 1.2mm 端壁上开一个闭合的口（约 9.3 × 3.6mm）（螺丝版左端加厚，口外另挖沉台）`
    : usbRecess <= 0.45 + CASE.pocket
      ? `插口离外壳外表面 ${usbRecess}mm，开金属壳大小的口，外面必须挖一圈胶壳大小、深 ${CASE.pocket}mm 的沉台`
      : `插口离外壳外表面 ${usbRecess}mm，太深：要加约 ${+(usbRecess - 0.45 + 0.1).toFixed(1)}mm 的 USB 舌片（CASE.tongue），否则口只能开到胶壳大小`;
  const msg = clash.length ? 'overlap: ' + clash.join(', ') : `layout OK, ${P.length} parts`;
  return { P, HOLES, HOLE_D, HOLE_K, BATT, SPK, E, clash, msg, svg, usb: { front: usbFront, recess: usbRecess, advice: usbAdvice } };
}

const main = make('main');
const jog = fs.existsSync(path.join(__dirname, '..', 'data', 'eda', VARIANTS.jog.file)) ? make('jog') : null;
module.exports = { ...main, jog };
if (require.main === module) { console.log(main.msg); console.log('USB: ' + main.usb.advice); if (jog) console.log('拨杆版: ' + jog.msg); }
