// 屏幕演示图：按 122×250 黑白屏（横着用，250 宽 × 122 高）画几个界面，放大 3 倍、套上机身外框，用 Edge 无头模式截成 PNG
// 用法：node tools/screens.js（先跑 wordbook.js、jpbook.js）
// 输出：docs/screens/index.html（所有界面）、docs/screens/1-word.png …
// 每个界面先画在 250×122 的画布上，再按亮度取阈值变成纯黑白，和真屏一样没有灰度。字体用 Windows 自带的：
// 中文宋体（12～16px 带点阵）、日文 MS Gothic、英文正文 Tahoma、音标 Segoe UI。真机用 lv_font_conv 生成的点阵字库，字形会略有不同
const fs = require('fs');
const path = require('path');
const { execFileSync } = require('child_process');

const root = path.resolve(__dirname, '..');
const OUT = path.join(root, 'docs', 'screens');
const EDGE = ['C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe', 'C:/Program Files/Microsoft/Edge/Application/msedge.exe'].find(p => fs.existsSync(p));

const en = JSON.parse(fs.readFileSync(path.join(root, 'data/books/dict.json'), 'utf8'));
const enBooks = JSON.parse(fs.readFileSync(path.join(root, 'data/books/books.json'), 'utf8'));
const ja = JSON.parse(fs.readFileSync(path.join(root, 'data/books_ja/dict.json'), 'utf8'));
const jaBooks = JSON.parse(fs.readFileSync(path.join(root, 'data/books_ja/books.json'), 'utf8'));
const pick = (d, w) => d.find(e => e.w === w);
const word = pick(en, 'abstract');
const cet4 = enBooks.find(b => b.name === '四级');
const DATA = {
  word,
  rank: cet4.words.indexOf(en.indexOf(word)) + 1,
  book: { name: cet4.name, count: cet4.count },
  ja: pick(ja, '気'),
  jaRank: jaBooks[1].words.indexOf(ja.indexOf(pick(ja, '気'))) + 1,
  jaBook: { name: jaBooks[1].name, count: jaBooks[1].count },
  books: [...enBooks.slice(0, 6), jaBooks[1]].map(b => ({ name: b.name, count: b.count })),
};

const SCREENS = [
  ['1-word', '单词页'],
  ['2-sense', '义项详情'],
  ['3-more', '词根、短语'],
  ['4-japanese', '日语单词页'],
  ['5-books', '选书'],
  ['6-done', '今日完成'],
];

const html = `<!doctype html>
<html lang="zh-CN"><head><meta charset="utf-8"><title>单词机屏幕演示</title>
<style>
  body { margin: 0; background: #e9e7e1; font-family: "Microsoft YaHei", sans-serif; }
  .one { display: block; }
  .all { display: flex; flex-wrap: wrap; gap: 8px; padding: 8px; }
  canvas { display: block; }
</style></head><body>
<div id="root"></div>
<script>
const DATA = ${JSON.stringify(DATA)};
const SCREENS = ${JSON.stringify(SCREENS)};
const W = 250, H = 122, S = 3;              // 屏幕像素、放大倍数
const INK = '#1f211c', PAPER = '#c9ccbf';   // 反射屏：深色像素、灰绿底
const F = {                                 // 三种字号 + 英文、音标、日文
  cn12: '12px SimSun', cn16: '16px SimSun', big: 'bold 30px Arial',
  en11: '12px SimSun', ph: '13px "Segoe UI"', jp12: '12px "MS Gothic"', jp16: '16px "MS Gothic"', jpBig: '40px "MS Gothic"',
  num: 'bold 22px Arial',
};

// ---------- 画在 250×122 上 ----------
function screen(draw) {
  const c = document.createElement('canvas'); c.width = W; c.height = H;
  const g = c.getContext('2d');
  g.fillStyle = '#fff'; g.fillRect(0, 0, W, H);
  g.fillStyle = '#000'; g.strokeStyle = '#000'; g.textBaseline = 'alphabetic';
  draw(g);
  // 取阈值：亮度低于 175 的算黑，其余白（真屏只有黑白两色；阈值偏高，音标的重音符这类细线才留得住）
  const im = g.getImageData(0, 0, W, H), d = im.data;
  for (let i = 0; i < d.length; i += 4) { const v = (d[i] * 3 + d[i + 1] * 6 + d[i + 2]) / 10 < 175 ? 0 : 255; d[i] = d[i + 1] = d[i + 2] = v; d[i + 3] = 255; }
  g.putImageData(im, 0, 0);
  return c;
}
const text = (g, s, x, y, font, align) => { g.font = font; g.textAlign = align || 'left'; g.fillText(s, x, y); };
const width = (g, s, font) => { g.font = font; return g.measureText(s).width; };
// 折行：英文按空格断词，中日文按字断
function wrap(g, s, font, maxW) {
  g.font = font;
  const toks = s.match(/[A-Za-z0-9'’,.;:!?()\\-…]+ ?|./gu) || [];
  const lines = []; let cur = '';
  for (const t of toks) {
    if (g.measureText(cur + t).width > maxW && cur) { lines.push(cur.trimEnd()); cur = t.trimStart(); }
    else cur += t;
  }
  if (cur) lines.push(cur.trimEnd());
  return lines;
}
// 截断到一行，超出加 …
function fit(g, s, font, maxW) {
  g.font = font;
  if (g.measureText(s).width <= maxW) return s;
  while (s && g.measureText(s + '…').width > maxW) s = s.slice(0, -1);
  return s + '…';
}
function hline(g, y, x0 = 0, x1 = W) { g.fillRect(x0, y, x1 - x0, 1); }
function battery(g, x, y, pct) {
  g.strokeRect(x + 0.5, y + 0.5, 15, 7); g.fillRect(x + 16, y + 2, 2, 4);
  g.fillRect(x + 2, y + 2, Math.round(12 * pct), 4);
}
// 顶部状态栏：左边书名和进度，右边电量
function status(g, left, right) {
  text(g, left, 3, 11, F.cn12);
  if (right) text(g, right, W - 26, 11, F.cn12, 'right');
  battery(g, W - 21, 3, 0.8);
  hline(g, 14);
}
// 反白的小标签（词性）
function tag(g, s, x, y, font) {
  const w = Math.ceil(width(g, s, font)) + 4;
  g.fillRect(x, y - 10, w, 12);
  g.fillStyle = '#fff'; text(g, s, x + 2, y, font); g.fillStyle = '#000';
  return w;
}
const P = { adj: 'adj.', n: 'n.', v: 'v.', adv: 'adv.' };

// ---------- 各个界面 ----------
const DRAW = {
  '1-word'(g) {
    const e = DATA.word;
    status(g, DATA.book.name + '  ' + DATA.rank + '/' + DATA.book.count, '今日 18/50');
    text(g, e.w, 5, 46, F.big);
    text(g, '/' + e.ph + '/', 6, 63, F.ph);
    let y = 84;
    for (const s of e.s) { text(g, fit(g, (P[s.p] || s.p) + ' ' + s.cn, F.cn16, W - 10), 5, y, F.cn16); y += 18; }
  },
  '2-sense'(g) {
    const e = DATA.word, s = e.s[0];
    status(g, e.w, '义项 1/' + e.s.length);
    const w = tag(g, s.p, 4, 29, F.cn12);
    text(g, s.cn, 4 + w + 4, 29, F.cn12);
    let y = 44;
    for (const l of wrap(g, s.en, F.en11, W - 8)) { text(g, l, 4, y, F.en11); y += 12; }
    hline(g, y - 6, 4, W - 4); y += 7;
    for (const l of wrap(g, s.ex[0], F.en11, W - 8)) { text(g, l, 4, y, F.en11); y += 12; }
    for (const l of wrap(g, s.ex[1], F.cn12, W - 8)) { text(g, l, 4, y + 1, F.cn12); y += 14; }
  },
  '3-more'(g) {
    const e = DATA.word;
    status(g, e.w, '词根 · 短语');
    let y = 29;
    const row = (k, v, font) => { tag(g, k, 4, y, F.cn12); text(g, fit(g, v, font, W - 40), 34, y, font); y += 15; };
    // 词根只写第一个意思：tract=draw · ab-=from
    row('词根', e.root.map(r => r[0].split(',')[0] + '=' + r[1].split(',')[0]).join(' · '), F.en11);
    row('词形', [e.fm.s, e.fm.p, e.fm.i].join('/'), F.en11);
    const p = e.phr[0];
    row('短语', p.w, F.en11);
    text(g, p.cn, 34, y, F.cn12); y += 14;
    // 英文例句最多两行，多了加 …
    const ls = wrap(g, p.ex[0], F.en11, W - 38);
    if (ls.length > 2) { ls.length = 2; ls[1] = fit(g, ls[1] + ' …', F.en11, W - 38); }
    for (const l of ls) { text(g, l, 34, y, F.en11); y += 12; }
    text(g, fit(g, p.ex[1], F.cn12, W - 38), 34, y + 1, F.cn12);
  },
  '4-japanese'(g) {
    const e = DATA.ja;
    status(g, 'JLPT ' + DATA.jaBook.name + '  ' + DATA.jaRank + '/' + DATA.jaBook.count, '今日 6/20');
    text(g, e.w, 6, 56, F.jpBig);
    text(g, e.r, 52, 34, F.jp16);
    let y = 74;
    e.s.forEach((s, i) => {
      const lb = '〔' + s.lb.split('・')[0] + '〕';
      g.font = F.jp12; const w = g.measureText(lb).width;
      text(g, lb, 4, y, F.jp12);
      text(g, fit(g, s.cn, F.cn12, W - 8 - w), 4 + w, y, F.cn12);
      y += 15;
    });
    // 右上角放一句例句
    const ex = e.s[0].ex;
    text(g, fit(g, ex[0], F.jp12, 150), 96, 32, F.jp12);
    text(g, fit(g, ex[1], F.cn12, 150), 96, 48, F.cn12);
  },
  '5-books'(g) {
    status(g, '选书', '');
    const learned = [1603, 1210, 1133, 120, 0, 0, 230];
    let y = 15;
    DATA.books.forEach((b, i) => {
      const sel = i === 2;
      if (sel) { g.fillRect(0, y, W, 15); g.fillStyle = '#fff'; }
      text(g, (i === 6 ? '日语 ' : '') + b.name, 6, y + 12, F.cn12);
      text(g, learned[i] + '/' + b.count, W - 66, y + 12, F.cn12, 'right');
      // 进度条
      const bx = W - 60, bw = 54;
      g.strokeStyle = sel ? '#fff' : '#000';
      g.strokeRect(bx + 0.5, y + 4.5, bw, 6);
      g.fillRect(bx + 2, y + 6, Math.round((bw - 3) * learned[i] / b.count), 3);
      g.fillStyle = '#000'; g.strokeStyle = '#000';
      y += 15;
    });
  },
  '6-done'(g) {
    status(g, '四级', '');
    text(g, '今天学完了', W / 2, 36, F.cn16, 'center');
    const cell = (x, n, label) => { text(g, String(n), x, 70, F.num, 'center'); text(g, label, x, 86, F.cn12, 'center'); };
    cell(42, 50, '新词'); cell(125, 38, '认识'); cell(208, 120, '复习');
    hline(g, 96, 8, W - 8);
    text(g, '连续 12 天  ·  四级已学 ' + DATA.rank + '/' + DATA.book.count, W / 2, 112, F.cn12, 'center');
  },
};

// ---------- 机身外框（顶边三个侧按键：拿在手里时按键边朝上，从左到右上、菜单、下；USB 在右端）----------
const BTN = ['上', '菜单', '下'];   // v0.4：三个侧按键（短按 / 长按各一个功能，见 README 第 9 节"屏幕演示"）
function frame(name, label) {
  const scr = screen(DRAW[name]);
  const pad = 34, top = 34, bodyW = W * S + pad * 2, bodyH = H * S + top * 2;
  const c = document.createElement('canvas');
  c.width = bodyW + 40; c.height = bodyH + 92;
  const g = c.getContext('2d');
  g.fillStyle = '#e9e7e1'; g.fillRect(0, 0, c.width, c.height);
  const bx = 20, by = 64;
  g.fillStyle = '#4a4d55'; g.font = '600 18px "Microsoft YaHei"'; g.fillText(label, bx + 4, 25);
  // 机身
  g.fillStyle = '#f6f5f1'; g.strokeStyle = '#b9b6ad'; g.lineWidth = 2;
  g.beginPath(); g.roundRect(bx, by, bodyW, bodyH, 22); g.fill(); g.stroke();
  // 右端 USB-C
  g.fillStyle = '#9a978f'; g.beginPath(); g.roundRect(bx + bodyW - 2, by + bodyH / 2 - 14, 6, 28, 3); g.fill();
  // 屏：先铺底色，再画黑像素
  const sx = bx + pad, sy = by + top;
  g.fillStyle = '#2b2d2a'; g.fillRect(sx - 6, sy - 6, W * S + 12, H * S + 12);
  g.fillStyle = PAPER; g.fillRect(sx, sy, W * S, H * S);
  const d = scr.getContext('2d').getImageData(0, 0, W, H).data;
  g.fillStyle = INK;
  for (let y = 0; y < H; y++) for (let x = 0; x < W; x++) if (d[(y * W + x) * 4] === 0) g.fillRect(sx + x * S, sy + y * S, S, S);
  // 顶边三个侧按键 + 名字（名字写在按键上面）
  BTN.forEach((t, i) => {
    const cx = sx + (W * S) * (i * 2 + 1) / (BTN.length * 2);
    g.fillStyle = '#c9c6bd'; g.beginPath(); g.roundRect(cx - 26, by - 7, 52, 9, 3); g.fill();
    g.fillStyle = '#4a4d55'; g.font = '15px "Microsoft YaHei"'; g.textAlign = 'center';
    g.fillText(t, cx, by - 14); g.textAlign = 'left';
  });
  return c;
}

async function main() {
  await Promise.all(['12px SimSun', '16px SimSun', '11px Tahoma', '13px "Segoe UI"', '12px "MS Gothic"', 'bold 30px Arial'].map(f => document.fonts.load(f, '中あa')));
  const q = new URLSearchParams(location.search).get('s');
  const root = document.getElementById('root');
  root.className = q ? 'one' : 'all';
  for (const [name, label] of SCREENS) if (!q || q === name) root.appendChild(frame(name, label));
  document.title = 'ready';
}
main();
</script></body></html>
`;

fs.mkdirSync(OUT, { recursive: true });
const page = path.join(OUT, 'index.html');
fs.writeFileSync(page, html);
console.log('写出 docs/screens/index.html');

if (!EDGE) { console.log('没找到 Edge，只生成了 HTML'); process.exit(0); }
const W = 250 * 3 + 34 * 2 + 40, H = 122 * 3 + 34 * 2 + 92;
const profile = path.join(require('os').tmpdir(), 'word-card-edge');
// Edge 偶尔卡住不退出（同一个配置目录被别的无头实例占着时），超时就再试一次
const shot = (png, name) => execFileSync(EDGE, ['--headless=new', '--disable-gpu', '--hide-scrollbars', '--force-device-scale-factor=1',
  '--user-data-dir=' + profile, '--virtual-time-budget=3000', `--window-size=${W},${H}`, '--screenshot=' + png,
  'file:///' + page.replace(/\\/g, '/') + '?s=' + name], { stdio: 'ignore', timeout: 30000 });
for (const [name] of SCREENS) {
  const png = path.join(OUT, name + '.png');
  try { shot(png, name); } catch (e) { console.log('  ' + name + ' 超时，重试'); shot(png, name); }
  console.log('截图', path.relative(root, png), fs.existsSync(png) ? fs.statSync(png).size + ' 字节' : '失败');
}
