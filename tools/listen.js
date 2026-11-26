// 生成读音试听网页 data/audio/listen.html：选书、点词播放、连续播放、标记有问题的词
// 用法：node tools/listen.js        然后用 Edge / Chrome 打开 data/audio/listen.html
// 网页读旁边的 af_heart/、vv11/ 里的 .opus 文件，文件名算法和 tts.py、audiopack.js 一样；
//   仓库里只存 <音色>.zip，目录不在时这里自动解一遍（解完的目录不进 git，随时可以删）
// 日语读音 11-19 起用 VOICEVOX 玄野武宏（vv11，按"写法|读音"算文件名）；要听原来的 Kokoro，把 JA_VOICE 改成 'jf_alpha'
const JA_VOICE = 'vv11';
const fs = require('fs'), path = require('path'), crypto = require('crypto');
const { ensureDir } = require('./audiozip');
const ROOT = path.join(__dirname, '..');
const key = (lang, t) => crypto.createHash('sha1').update(lang + '|' + t, 'utf8').digest('hex').slice(0, 16);
const short = (s, n) => { s = (s || '').replace(/\s+/g, ' ').trim(); return s.length > n ? s.slice(0, n) + '…' : s; };

const data = { words: {}, books: [] };
for (const [dir, lang, voice, label] of [['books', 'en-us', 'af_heart', '英语（美音 af_heart）'], ['books_ja', 'ja', JA_VOICE, JA_VOICE === 'vv11' ? '日语（VOICEVOX:玄野武宏）' : '日语（' + JA_VOICE + '）']]) {
  const books = JSON.parse(fs.readFileSync(path.join(ROOT, 'data', dir, 'books.json'), 'utf8'));
  const dict = JSON.parse(fs.readFileSync(path.join(ROOT, 'data', dir, 'dict.json'), 'utf8'));
  const ja = lang === 'ja';
  const list = [], at = new Map(), sameKey = new Map();
  const idOf = i => {
    if (at.has(i)) return at.get(i);
    const e = dict[i];
    const r0 = (e.r || '').split('・')[0];
    const text = !ja ? e.w : voice.startsWith('vv') ? e.w + (r0 ? '|' + r0 : '') : (r0 || e.w);
    const gloss = ja ? (e.s && e.s[0] ? e.s[0].cn : (e.en || '')) : ((e.cn && e.cn[0]) || (e.s && e.s[0] && e.s[0].cn) || '');
    const k = key(lang, text);
    list.push([e.w, ja ? (e.r || '') : (e.ph || ''), short(gloss, 28), k]);
    at.set(i, list.length - 1);
    if (!sameKey.has(k)) sameKey.set(k, new Set());
    sameKey.get(k).add(e.w);
    return list.length - 1;
  };
  for (const b of books) data.books.push({ tag: b.tag, name: b.name, lang: ja ? 'ja' : 'en', ids: b.words.map(idOf) });
  // 日语同音词：同一个读音文件被几个词共用，在网页上标出来
  for (const row of list) {
    const s = sameKey.get(row[3]);
    row.push(s.size > 1 ? [...s].filter(w => w !== row[0]).join('、') : '');
  }
  data.words[ja ? 'ja' : 'en'] = { voice, label, list };
}

const json = JSON.stringify(data).replace(/</g, String.fromCharCode(92) + 'u003c');
const html = `<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>读音试听</title>
<style>
:root { --bg:#fafaf8; --fg:#1d1d1b; --mute:#77756f; --line:#e6e4de; --hi:#fff3c4; --acc:#2f6fdb; --bad:#c8322b; --card:#fff; }
@media (prefers-color-scheme: dark) { :root { --bg:#17171a; --fg:#e8e6e1; --mute:#9a978f; --line:#2c2c31; --hi:#3a3420; --acc:#7aa7ff; --bad:#ff7b72; --card:#1f1f23; } }
* { box-sizing: border-box; }
body { margin: 0; background: var(--bg); color: var(--fg); font: 15px/1.5 system-ui, "Microsoft YaHei", sans-serif; }
header { position: sticky; top: 0; background: var(--bg); border-bottom: 1px solid var(--line); padding: 10px 16px; display: flex; flex-wrap: wrap; gap: 8px; align-items: center; z-index: 1; }
select, input, button { font: inherit; color: inherit; background: var(--card); border: 1px solid var(--line); border-radius: 6px; padding: 5px 9px; }
button { cursor: pointer; }
button.on { border-color: var(--acc); color: var(--acc); }
input[type=search] { width: 12em; }
#info { color: var(--mute); font-size: 13px; }
#help { color: var(--mute); font-size: 12px; width: 100%; }
main { padding: 0 16px 40vh; }
.row { display: grid; grid-template-columns: 3.6em minmax(7em, max-content) minmax(5em, 12em) 1fr auto; gap: 10px; align-items: baseline; padding: 5px 6px; border-bottom: 1px solid var(--line); cursor: pointer; }
.row:hover { background: color-mix(in srgb, var(--hi) 50%, transparent); }
.row.cur { background: var(--hi); }
.n { color: var(--mute); font-size: 12px; text-align: right; font-variant-numeric: tabular-nums; }
.w { font-weight: 600; font-size: 17px; }
.p { color: var(--mute); font-family: "Segoe UI", sans-serif; }
.g { color: var(--mute); font-size: 13px; overflow: hidden; white-space: nowrap; text-overflow: ellipsis; }
.g .same { color: var(--acc); }
.f { font-size: 12px; padding: 1px 7px; border-radius: 10px; }
.row.bad .w { color: var(--bad); }
.row.bad .f { border-color: var(--bad); color: var(--bad); }
#out { width: 100%; height: 8em; margin-top: 6px; font: 13px/1.4 monospace; display: none; }
@media (max-width: 640px) { .row { grid-template-columns: 3em 1fr auto; } .p, .g { grid-column: 2 / 3; } }
</style>
</head>
<body>
<header>
  <select id="book"></select>
  <input id="q" type="search" placeholder="搜索单词 / 读音">
  <button id="auto">连续播放</button>
  <select id="gap" title="连续播放时词和词之间的间隔"><option value="300">间隔 0.3 秒</option><option value="800" selected>间隔 0.8 秒</option><option value="1500">间隔 1.5 秒</option></select>
  <button id="only">只看有问题的</button>
  <button id="copy">复制有问题的词</button>
  <span id="info"></span>
  <div id="help">点一行播放；↑ ↓ 换词并播放，空格重听，Enter 连续播放 / 停，F 标记有问题。标记存在这个浏览器里，复制出来发给 Claude 就行。蓝字是同音词（日语按读音合成，共用一个读音）。</div>
  <textarea id="out" readonly></textarea>
</header>
<main id="list"></main>
<audio id="au" preload="auto"></audio>
<script>
const D = ${json};
const $ = id => document.getElementById(id);
const au = $('au');
let rows = [], cur = -1, auto = false, onlyBad = false, timer = 0;
const store = { get(k, d) { try { return JSON.parse(localStorage.getItem(k)) ?? d; } catch (e) { return d; } }, set(k, v) { try { localStorage.setItem(k, JSON.stringify(v)); } catch (e) {} } };
let flags = store.get('wc-listen-flags', {});
const esc = s => String(s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' })[c]);

for (const [i, b] of D.books.entries()) {
  const o = document.createElement('option');
  o.value = i; o.textContent = (b.lang === 'ja' ? 'JLPT ' + b.name : b.name) + '（' + b.ids.length + '）';
  $('book').append(o);
}
$('book').value = store.get('wc-listen-book', 0);

function book() { return D.books[$('book').value]; }
function render() {
  const b = book(), W = D.words[b.lang], q = $('q').value.trim().toLowerCase();
  rows = [];
  b.ids.forEach((id, n) => {
    const r = W.list[id];
    const fk = W.voice + '/' + r[3];
    if (q && !(r[0].toLowerCase().includes(q) || r[1].toLowerCase().includes(q))) return;
    if (onlyBad && !flags[fk + '|' + r[0]]) return;
    rows.push({ n, r, fk, voice: W.voice });
  });
  $('list').innerHTML = rows.map((x, i) => {
    const bad = flags[x.fk + '|' + x.r[0]];
    return '<div class="row' + (bad ? ' bad' : '') + '" data-i="' + i + '"><span class="n">' + (x.n + 1) + '</span><span class="w">' + esc(x.r[0]) + '</span><span class="p">' + esc(x.r[1]) + '</span><span class="g">' + (x.r[5] ? '<span class="same">同音 ' + esc(x.r[5]) + '</span>　' : '') + esc(x.r[2]) + '</span><button class="f">' + (bad ? '有问题 ✓' : '有问题') + '</button></div>';
  }).join('');
  const nb = Object.keys(flags).length;
  $('info').textContent = W.label + '，显示 ' + rows.length + ' 个' + (nb ? '；已标记 ' + nb + ' 个' : '');
  cur = -1;
}
function rowEl(i) { return $('list').children[i]; }
function play(i, scroll = true) {
  if (i < 0 || i >= rows.length) { stopAuto(); return; }
  if (cur >= 0 && rowEl(cur)) rowEl(cur).classList.remove('cur');
  cur = i;
  const el = rowEl(i); el.classList.add('cur');
  if (scroll) el.scrollIntoView({ block: 'center', behavior: 'smooth' });
  clearTimeout(timer);
  au.src = rows[i].fk + '.opus';
  au.play().catch(() => {});
}
function stopAuto() { auto = false; clearTimeout(timer); $('auto').classList.remove('on'); $('auto').textContent = '连续播放'; }
function toggleAuto() {
  if (auto) return stopAuto();
  auto = true; $('auto').classList.add('on'); $('auto').textContent = '停止';
  play(cur < 0 ? 0 : cur);
}
au.addEventListener('ended', () => { if (auto) timer = setTimeout(() => play(cur + 1), +$('gap').value); });
au.addEventListener('error', () => { $('info').textContent = '播放失败：' + (rows[cur] ? rows[cur].r[0] : '') + '（找不到文件或浏览器不支持 Opus）'; if (auto) timer = setTimeout(() => play(cur + 1), 300); });
function flag(i) {
  const x = rows[i], k = x.fk + '|' + x.r[0];
  if (flags[k]) delete flags[k]; else flags[k] = book().name + '\\t' + x.r[0] + (x.r[1] ? '\\t' + x.r[1] : '');
  store.set('wc-listen-flags', flags);
  const el = rowEl(i), bad = !!flags[k];
  el.classList.toggle('bad', bad);
  el.querySelector('.f').textContent = bad ? '有问题 ✓' : '有问题';
  const nb = Object.keys(flags).length;
  $('info').textContent = D.words[book().lang].label + '，显示 ' + rows.length + ' 个' + (nb ? '；已标记 ' + nb + ' 个' : '');
}
$('list').addEventListener('click', e => {
  const el = e.target.closest('.row'); if (!el) return;
  const i = +el.dataset.i;
  if (e.target.classList.contains('f')) flag(i); else play(i, false);
});
$('book').addEventListener('change', () => { store.set('wc-listen-book', $('book').value); stopAuto(); $('q').value = ''; render(); window.scrollTo(0, 0); });
$('q').addEventListener('input', () => { stopAuto(); render(); });
$('auto').addEventListener('click', toggleAuto);
$('only').addEventListener('click', () => { onlyBad = !onlyBad; $('only').classList.toggle('on', onlyBad); stopAuto(); render(); });
$('copy').addEventListener('click', () => {
  const t = Object.values(flags).join('\\n');
  const out = $('out'); out.style.display = 'block'; out.value = t || '还没有标记';
  out.select();
  (navigator.clipboard ? navigator.clipboard.writeText(t) : Promise.reject()).then(() => { $('info').textContent = '已复制 ' + Object.keys(flags).length + ' 个'; }, () => {});
});
document.addEventListener('keydown', e => {
  if (e.target.tagName === 'INPUT' || e.target.tagName === 'SELECT' || e.target.tagName === 'TEXTAREA') return;
  if (e.key === 'ArrowDown') { e.preventDefault(); stopAuto(); play(cur + 1); }
  else if (e.key === 'ArrowUp') { e.preventDefault(); stopAuto(); play(Math.max(0, cur - 1)); }
  else if (e.key === ' ') { e.preventDefault(); if (cur >= 0) play(cur, false); else play(0); }
  else if (e.key === 'Enter') { e.preventDefault(); toggleAuto(); }
  else if (e.key === 'f' || e.key === 'F') { if (cur >= 0) flag(cur); }
});
render();
</script>
</body>
</html>
`;
for (const voice of ['af_heart', JA_VOICE]) ensureDir(voice);       // 目录没了（只有 zip）就先解一遍，网页要按文件路径取
const out = path.join(ROOT, 'data', 'audio', 'listen.html');
fs.writeFileSync(out, html);
console.log('输出 ' + path.relative(ROOT, out) + '，' + (Buffer.byteLength(html) / 1048576).toFixed(2) + 'MB，' + data.books.length + ' 本书');
