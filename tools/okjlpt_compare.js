// 新旧日语读音对比页：同一批 N5 单词，把原来的 VOICEVOX / Nanami 读音和 okjlpt 新下的读音并排放
//
//   node tools/okjlpt_compare.js            挑 20 个词 → data/audio/okjlpt_compare.html
//   node tools/okjlpt_compare.js --all      全部 540 个能对上的词
//   node tools/okjlpt_compare.js --count 40 挑 40 个
//
// 输入：
//   data/src/jlpt/okjlpt/n5.json      新表（tools/okjlpt.py 抓的），id → 读音
//   data/audio/okjlpt_opus/<id>.opus  新读音 okjlpt 的 VOICEVOX（tools/okjlpt.py --opus 转的）
//   data/audio/okjlpt_nanami/<键>.opus 新读音 Nanami 重合成（tools/okjlpt_nanami.py，按读音算键）
//   data/books_ja/books.json|dict.json 旧 N5 词书，w/r → 旧读音的文件名
//   data/audio/vv11.zip               旧读音 VOICEVOX 玄野武宏（按"写法|读音"算键），没有目录时自动解
//   data/audio/nanami/                旧读音 Nanami / edge（按读数算键）
//
// 网页是 Ogg Opus，Chrome / Edge 能直接播；Firefox 也行。Safari 不支持 Opus，别用它看。
const fs = require('fs'), path = require('path'), crypto = require('crypto');
const { ensureDir } = require('./audiozip');

const ROOT = path.join(__dirname, '..');
const key = (lang, t) => crypto.createHash('sha1').update(lang + '|' + t, 'utf8').digest('hex').slice(0, 16);
const OUT = path.join(ROOT, 'data', 'audio', 'okjlpt_compare.html');

const args = process.argv.slice(2);
const ALL = args.includes('--all');
const COUNT = ALL ? Infinity : Number((args[args.indexOf('--count') + 1]) || 20);

// ---------- 数据 ----------
const newRows = JSON.parse(fs.readFileSync(path.join(ROOT, 'data', 'src', 'jlpt', 'okjlpt', 'n5.json'), 'utf8'));
const newByKey = new Map();                       // 写法 → [词条]
for (const r of newRows) {
  if (!newByKey.has(r.word)) newByKey.set(r.word, []);
  newByKey.get(r.word).push(r);
}

const books = JSON.parse(fs.readFileSync(path.join(ROOT, 'data', 'books_ja', 'books.json'), 'utf8'));
const dict = JSON.parse(fs.readFileSync(path.join(ROOT, 'data', 'books_ja', 'dict.json'), 'utf8'));
const oldN5 = books.find(b => b.tag === 'n5');
const oldEntries = oldN5.words.map(i => dict[i]);

ensureDir('vv11');                                 // 没有 vv11/ 目录就从 zip 解出来
const files = {};
for (const [v, d] of [['vv11', path.join(ROOT, 'data', 'audio', 'vv11')],
                      ['nanami', path.join(ROOT, 'data', 'audio', 'nanami')],
                      ['new', path.join(ROOT, 'data', 'audio', 'okjlpt_opus')],
                      ['newna', path.join(ROOT, 'data', 'audio', 'okjlpt_nanami')]]) {
  files[v] = new Set(fs.existsSync(d) ? fs.readdirSync(d).map(f => f.replace(/\.opus$/, '')) : []);
}

// ---------- 找能对上的词 ----------
const rows = [];
for (const e of oldEntries) {
  const w = e.w;
  const r = (e.r || '').split('・')[0];
  const cands = newByKey.get(w) || [];
  const m = r ? cands.find(x => x.reading === r) : cands[0];
  if (!m) continue;
  // 键和 audiopack.js 的 textOf() 完全一致：
  //   VOICEVOX（vv11）按"写法|读音"算，没有读音时只有写法；Nanami 按读音算，没读音就用写法
  const vv = key('ja', w + (r ? '|' + r : ''));
  const na = key('ja', r || w);
  const nn = key('ja', m.reading);                 // 新 Nanami 按新表的读音算
  const row = {
    w, r: r || m.reading, meaning: m.meaning,
    vv: files.vv11.has(vv) ? vv : null,
    na: files.nanami.has(na) ? na : null,
    nid: files.new.has(m.id) ? m.id : null,
    nn: files.newna.has(nn) ? nn : null,
  };
  if (!row.vv && !row.na && !row.nid && !row.nn) continue;
  rows.push(row);
}

// ---------- 挑词：确定性挑法，覆盖长短、汉字/假名、有无旧读音 ----------
if (!ALL && rows.length > COUNT) {
  const score = x => (x.w.length >= 3 ? 2 : 0) + (/[一-鿿]/.test(x.w) ? 1 : 0) + (x.vv ? 1 : 0);
  const sorted = [...rows].sort((a, b) => score(b) - score(a) || a.w.localeCompare(b.w, 'ja'));
  const picked = [], step = sorted.length / COUNT;
  for (let i = 0; i < COUNT; i++) picked.push(sorted[Math.floor(i * step)]);
  rows.length = 0;
  rows.push(...picked.sort((a, b) => a.w.localeCompare(b.w, 'ja')));
}
rows.sort((a, b) => a.w.localeCompare(b.w, 'ja'));

const esc = s => String(s == null ? '' : s).replace(/[&<>"]/g, c => ({ '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' }[c]));
const play = (dir, f) => f ? `<button class="p" data-src="${dir}/${f}.opus">▶</button>` : '<span class="na">—</span>';

const html = `<!doctype html>
<meta charset="utf-8">
<title>N5 读音对比（${rows.length} 词）</title>
<style>
  :root { color-scheme: light dark; }
  body { font: 15px/1.5 system-ui, "Segoe UI", sans-serif; margin: 0; padding: 24px 20px 80px; }
  h1 { font-size: 20px; margin: 0 0 4px; }
  .sub { color: #888; font-size: 13px; margin-bottom: 20px; }
  table { border-collapse: collapse; width: 100%; max-width: 1180px; }
  th, td { text-align: left; padding: 10px 12px; border-bottom: 1px solid #8883; vertical-align: middle; }
  th { font-size: 12px; font-weight: 600; color: #888; text-transform: none; position: sticky; top: 0; background: Canvas; }
  th.new { color: #2563eb; }
  td.num { color: #aaa; font-size: 12px; width: 32px; }
  .w { font-size: 22px; font-weight: 600; }
  .r { color: #777; font-size: 13px; margin-left: 6px; }
  .m { color: #999; font-size: 12px; }
  button.p { font: inherit; cursor: pointer; border: 1px solid #8886; background: transparent; color: inherit;
             border-radius: 8px; padding: 5px 14px; min-width: 46px; }
  button.p:hover { background: #8882; }
  button.p.on { background: #3b82f6; border-color: #3b82f6; color: #fff; }
  .na { color: #bbb; }
  .bar { position: fixed; left: 0; right: 0; bottom: 0; background: Canvas; border-top: 1px solid #8884;
         padding: 10px 20px; display: flex; gap: 12px; align-items: center; font-size: 13px; }
  .bar button { font: inherit; padding: 6px 14px; border-radius: 8px; border: 1px solid #8886; background: transparent; color: inherit; cursor: pointer; }
</style>
<h1>N5 读音对比</h1>
<div class="sub">
  ${rows.length} 个词 · 旧 vv11 / 旧 Nanami / 新 okjlpt（VOICEVOX）/ <b>新 Nanami -20%</b>（都是 20kbps Opus）<br>
  点 ▶ 播放，点“连续播放”从当前行往下自动过
</div>
<table>
  <thead><tr><th></th><th>词</th><th>旧 vv11</th><th>旧 Nanami</th><th>新 okjlpt</th><th class="new">新 Nanami</th></tr></thead>
  <tbody>
  ${rows.map((r, i) => `<tr data-i="${i}">
    <td class="num">${i + 1}</td>
    <td><span class="w">${esc(r.w)}</span><span class="r">${esc(r.r)}</span><div class="m">${esc(r.meaning)}</div></td>
    <td>${play('vv11', r.vv)}</td>
    <td>${play('nanami', r.na)}</td>
    <td>${play('okjlpt_opus', r.nid)}</td>
    <td>${play('okjlpt_nanami', r.nn)}</td>
  </tr>`).join('\n')}
  </tbody>
</table>
<div class="bar">
  <button id="seq">连续播放（全部列）</button>
  <button id="stop">停止</button>
  <span id="status"></span>
</div>
<audio id="au"></audio>
<script>
const au = document.getElementById('au');
const status = document.getElementById('status');
let queue = [], cur = null, seqOn = false;

function stopAll() { seqOn = false; queue = []; au.pause(); au.removeAttribute('src'); cur = null;
  document.querySelectorAll('button.p.on').forEach(b => b.classList.remove('on'));
  document.getElementById('seq').textContent = '连续播放（全部三列）'; status.textContent = ''; }

function play(btn, cb) {
  au.pause();
  document.querySelectorAll('button.p.on').forEach(b => b.classList.remove('on'));
  btn.classList.add('on'); cur = btn;
  au.src = btn.dataset.src;
  au.onended = () => { btn.classList.remove('on'); cb && cb(); };
  au.onerror = () => { btn.classList.remove('on'); status.textContent = '播放失败：' + btn.dataset.src;
    document.querySelectorAll('button.p.on').forEach(b => b.classList.remove('on')); cb && cb(); };
  au.play().catch(() => { status.textContent = '浏览器拒绝播放（Opus 需要 Chrome/Edge/Firefox）'; cb && cb(); });
}
document.querySelectorAll('button.p').forEach(btn => btn.onclick = () => { seqOn = false; queue = []; play(btn); });

document.getElementById('seq').onclick = () => {
  if (seqOn) { stopAll(); return; }
  // 每一行三列依次播，行内跳过没有的
  queue = [];
  document.querySelectorAll('tbody tr').forEach(tr => {
    tr.querySelectorAll('button.p').forEach(b => queue.push(b));
  });
  if (!queue.length) return;
  seqOn = true;
  document.getElementById('seq').textContent = '停止连续播放';
  const next = () => {
    if (!seqOn || !queue.length) { stopAll(); return; }
    const b = queue.shift();
    status.textContent = b.closest('tr').querySelector('.w').textContent;
    play(b, next);
  };
  next();
};
document.getElementById('stop').onclick = stopAll;
document.addEventListener('keydown', e => { if (e.key === 'Escape') stopAll(); });
</script>
`;

fs.writeFileSync(OUT, html);
const cnt = k => rows.filter(r => r[k]).length;
console.log(`对比页 ${path.relative(ROOT, OUT)}：${rows.length} 词（旧 vv11 ${cnt('vv')}，旧 Nanami ${cnt('na')}，`
  + `新 okjlpt ${cnt('nid')}，新 Nanami ${cnt('nn')}）`);
console.log('用 Chrome / Edge 打开（Safari 不支持 Opus）');
