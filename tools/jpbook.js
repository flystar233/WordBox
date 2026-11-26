// 日语词书：JLPT N5～N1 词表 + 小学馆日汉辞典，生成一份去重的总词典 + 每级一本书的词号表
// 用法：node tools/jpbook.js
// 输入（data/src/，原始数据，不改）：
//   jlpt/n5.csv … n1.csv、LICENSE   open-anki-jlpt-decks（MIT，github.com/jamsinclair/open-anki-jlpt-decks，数据来自 tanos.co.uk）：
//                                    词表、读音、英文释义（小学馆里查不到的词用英文释义）
//   shogakukan/nichu.mdx            小学馆日汉辞典（网友转制，商业词典，只能自用，不能分发）：中文释义、日中例句、惯用句
// 输出（data/books_ja/）：
//   dict.json   总词典，一行一个词条，按读音（五十音）排，行号就是词号
//   books.json  每级一本书：名字、词数、词号表（按读音排）
// 词条字段：
//   w 写法（JLPT 词表的第一个写法）  alt 其他写法  r 读音（和 w 一样时不写）
//   s 义项（小学馆，最多 MAX_SENSE 个）：{lb 小学馆的义项提示（日文，如"樹木"）, cn 中文释义, ex [日文例句, 中文翻译]}
//   phr 惯用句（最多 MAX_PHRASE 个）：{w, cn, ex}
//   en 英文释义（只有小学馆里查不到的词才有，来自 JLPT 词表）
//   lv JLPT 级别（5～1）  bk 收在哪本书（N5 = 0 … N1 = 4）
const fs = require('fs');
const path = require('path');
const { readMdx } = require('./mdx');

const root = path.resolve(__dirname, '..');
const SRC = path.join(root, 'data', 'src');
const OUT = path.join(root, 'data', 'books_ja');
const LEVELS = [['n5', 'N5', 5], ['n4', 'N4', 4], ['n3', 'N3', 3], ['n2', 'N2', 2], ['n1', 'N1', 1]];
const MAX_SENSE = 3;
const MAX_PHRASE = 3;

// ---------- 小学馆：读取、拆开粘连的词条 ----------
// 转制版里以"⇒参见"结尾的词条和下一条粘在一起，下一条以"读音 编号  \r\n<br>读音\r\n<br>"开头
const KANA = '぀-ヿー・～〜ー・';
const GLUE = new RegExp(`([${KANA}A-Za-z0-9\\-]+(?: \\d+)?) *\\r?\\n<br>([${KANA}A-Za-z0-9\\-]+)\\r?\\n<br>`, 'g');
const entries = [];   // [读音（不带编号）, html]
let glued = 0;
for (const [k, h] of readMdx(path.join(SRC, 'shogakukan', 'nichu.mdx')).entries) {
  const cuts = [];
  for (const x of h.matchAll(GLUE)) if (x.index > 0 && x[1].replace(/ \d+$/, '') === x[2]) cuts.push(x.index);
  glued += cuts.length;
  let key = k.trim(), prev = 0;
  for (const c of cuts) {
    entries.push([key.replace(/ \d+$/, ''), h.slice(prev, c)]);
    key = h.slice(c).match(/^([^\r\n]*?) *\r?\n/)[1].trim();
    prev = c + h.slice(c).indexOf('\n') + 1;
  }
  entries.push([key.replace(/ \d+$/, ''), h.slice(prev)]);
}

const kata2hira = s => s.replace(/[ァ-ヶ]/g, c => String.fromCharCode(c.charCodeAt(0) - 0x60));
const formsOf = h => {
  const kj = (h.match(/【([^】]+)】/) || [])[1];
  return kj ? kj.split(/[・･]/).map(f => f.replace(/[（(][^）)]*[）)]/g, '').replace(/[▲△×▽◇＝]/g, '').trim()).filter(Boolean) : [];
};
const byReading = new Map(), byForm = new Map();
const add = (m, k, i) => { if (!m.has(k)) m.set(k, []); m.get(k).push(i); };
entries.forEach(([r, h], i) => {
  add(byReading, kata2hira(r.replace(/[-‐]/g, '')), i);
  for (const f of formsOf(h)) add(byForm, f, i);
});

// ---------- 小学馆 HTML 解析 ----------
// 转制版里有私用区字符（U+E46E 等），是"参见 / 同上"一类的符号，换成 →
const PUA = new RegExp('[' + String.fromCharCode(0xE000) + '-' + String.fromCharCode(0xF8FF) + ']', 'g');
const strip = s => s.replace(/<[^>]+>/g, '').replace(/&nbsp;/g, ' ').replace(/┏/g, '').replace(PUA, '→').trim();
// 去拼音：拉丁字母、空格、・和括号连成的一串，里面有声调符号就删掉
// （照旧zhàojiù、这zhè・zhèi、和〔跟〕往常一样hé〔gēn〕 wǎngcháng、（防）雨窗（fáng）yǔchuāng、颐和园Yíhéyuán）。
// 串尾的左括号、串头的右括号属于后面 / 前面的中文，留着
const TONE = /[āáǎàēéěèīíǐìōóǒòūúǔùǖǘǚǜĀÁǍÀĒÉĚÈĪÍǏÌŌÓǑÒŪÚǓÙ]/;
const dePinyin = s => s.replace(/[A-Za-zāáǎàēéěèīíǐìōóǒòūúǔùǖǘǚǜüÜĀÁǍÀĒÉĚÈĪÍǏÌŌÓǑÒŪÚǓÙ'’ ・〔〕（）()]+/g, run => {
  if (!TONE.test(run)) return run;
  const head = run.match(/^[）)〕 ]*/)[0], tail = run.match(/[（(〔 ]*$/)[0];
  const mid = run.slice(head.length, run.length - tail.length);
  // 中间的括号要成对，不成对说明夹着中文的括号，保守起见只删字母
  const bal = (mid.match(/[（(〔]/g) || []).length === (mid.match(/[）)〕]/g) || []).length;
  return head.trim() + (bal ? '' : mid.replace(/[A-Za-zāáǎàēéěèīíǐìōóǒòūúǔùǖǘǚǜüÜĀÁǍÀĒÉĚÈĪÍǏÌŌÓǑÒŪÚǓÙ'’ ・]+/g, '')) + tail.trim();
}).replace(/ +([，；。！？、）,;])/g, '$1').replace(/ {2,}/g, ' ').trim();
// 中文里的半角标点换全角
const fullPunct = s => s.replace(/,/g, '，').replace(/;/g, '；').replace(/\?/g, '？').replace(/!/g, '！').replace(/\(/g, '（').replace(/\)/g, '）');
const cnText = s => fullPunct(dePinyin(strip(s).replace(/[．.]?⇒.*$/, '')));
const jpText = s => strip(s);

function parseEntry(h) {
  const senses = [], phrases = [];
  let mode = 'sense';      // sense / phrase / note（【注意】这类说明，跳过）
  let target = null;       // 当前例句挂在哪（义项或惯用句）
  let pendingPos;          // 【１】〔名〕这种词性块的词性，给下一个义项
  // 段落：<p> 分段；有的例句没用 <p>，是"\r\n<br>"接着写的
  // 第一段（<p> 前面）：读音行、【汉字写法】行之后如果还有字，就是释义（假名词没有【】行，释义直接接在读音后面）
  const parts = h.split('<p>');
  const head = parts[0].replace(/^\s*<br>[^\r\n<]*/, '').replace(/<br><font color=red>【[^】]*】<\/font>(<br>)?/, '');
  const paras = [...(strip(head) ? [head.replace(/^\s*(<br>)?/, '')] : []), ...parts.slice(1)].flatMap(p => p.split(/\r?\n<br>/));
  const addEx = (jp, cn) => {
    if (!target || !jp || !cn) return;
    target.nEx = (target.nEx || 0) + 1;
    if (!target.ex) target.ex = [jp, cn];
  };
  for (let p of paras) {
    p = p.trim();
    if (!p) continue;
    const num = p.match(/^\(\d+[)）]/);
    if (num && mode === 'phrase') {
      // 惯用句下面的分义项（～がつく (1) 注意到 (2) 细心…）：归到惯用句，第一个当它的释义
      const ph = phrases[phrases.length - 1];
      if (ph && !ph.cn) ph.cn = cnText(p.slice(num[0].length).replace(/^<font color=red>〔[^〕]*〕<\/font>(<br>)?/, ''));
      target = ph;
      continue;
    }
    if (num) {
      p = p.slice(num[0].length);
      let lb = (p.match(/^<font color=red>〔([^〕]*)〕<\/font>/) || [])[1];
      if (lb) p = p.replace(/^<font color=red>〔[^〕]*〕<\/font>(<br>)?/, '');
      else { const m = p.match(/^［([^］]*)］/); if (m) { lb = m[1]; p = p.slice(m[0].length); } }
      target = { p: pendingPos, lb, cn: cnText(p) };
      pendingPos = undefined;
      senses.push(target); mode = 'sense';
      continue;
    }
    if (p.includes('<font color=green>例：')) {
      p = p.replace(/^<font color=green>例：<\/font><br>(<font color=black>)?/, '');
      const blk = p.match(/^<font color=red>【([^】]+)】<\/font><br>/);
      if (blk) {
        p = p.slice(blk[0].length);
        if (blk[1] === '慣用句') mode = 'phrase';
        else if (/^[０-９0-9]+$/.test(blk[1])) {
          // 按词性分块：【１】〔名〕〔形動〕释义；释义为空的，词性给后面带编号的义项
          const pos = [];
          for (let m; (m = p.match(/^<font color=red>〔([^〕]*)〕<\/font>(<br>)?/));) { pos.push(m[1]); p = p.slice(m[0].length); }
          pendingPos = pos.join('・') || undefined;
          mode = 'sense';
          if (strip(p)) { target = { p: pendingPos, cn: cnText(p) }; senses.push(target); pendingPos = undefined; }
          continue;
        } else { mode = 'note'; continue; }
      } else if (mode === 'note') mode = target && phrases.includes(target) ? 'phrase' : 'sense';
    }
    if (mode === 'note') continue;
    const [jp, ...rest] = p.split('<br>');
    const blue = rest.join('<br>').match(/<font color=blue>([\s\S]*)/);
    if (blue) { addEx(jpText(jp), cnText(blue[1])); continue; }
    if (mode === 'phrase' && rest.length) {
      target = { w: jpText(jp), cn: cnText(rest.join('')) };
      if (target.w) phrases.push(target);   // 释义可能在后面的 (1)(2) 里
      continue;
    }
    // 没编号的第一段 = 唯一的义项
    if (!senses.length && mode === 'sense') { target = { cn: cnText(p) }; senses.push(target); }
  }
  return {
    senses: senses.filter(s => s.cn).map(s => {
      s.nEx = s.nEx || 0;
      return s;
    }),
    // 释义只是"→另一个惯用句"的（角を出す → 角を生やす）不算
    phrases: phrases.filter(x => x.cn && !/^→/.test(x.cn)).map(({ w, cn, ex }) => (ex ? { w, cn, ex } : { w, cn })),
  };
}
// 小学馆的义项不按常用程度排（気 第一条是"自然界的气"，常用的"心情"在第 7 条）：
// 超过 MAX_SENSE 个时取例句最多的几个，输出仍按原顺序
function pickSenses(all) {
  // 有别的义项时，去掉只写着参见（→xxx）的
  if (all.some(s => !/^→/.test(s.cn))) all = all.filter(s => !/^→/.test(s.cn));
  const keep = all.map((s, i) => [s.nEx, i]).sort((a, b) => b[0] - a[0] || a[1] - b[1]).slice(0, MAX_SENSE).map(x => x[1]).sort((a, b) => a - b);
  return keep.map(i => {
    const o = {};
    for (const k of ['p', 'lb', 'cn', 'ex']) if (all[i][k]) o[k] = all[i][k];
    return o;
  });
}

// ---------- JLPT 词表 ----------
function parseCsv(text) {
  const rows = []; let row = [], v = '', q = false;
  for (let i = 0; i < text.length; i++) {
    const c = text[i];
    if (q) { if (c === '"') { if (text[i + 1] === '"') { v += '"'; i++; } else q = false; } else v += c; }
    else if (c === '"') q = true;
    else if (c === ',') { row.push(v); v = ''; }
    else if (c === '\n') { row.push(v.replace(/\r$/, '')); rows.push(row); row = []; v = ''; }
    else v += c;
  }
  if (v || row.length) { row.push(v); rows.push(row); }
  return rows;
}
const clean = s => s.replace(/[（(][^）)]*[）)]/g, '').replace(/[～〜~]/g, '').replace(/\s+/g, '').trim();
const isKana = f => /^[぀-ヿーー]+$/.test(f);

// 找小学馆词条：汉字写法 + 读音；假名词按读音；只按汉字；读音只有一条。都找不到再去掉 お/ご 前缀、する / に / と 结尾试一遍
const how = {};
function match(forms0, rds0) {
  const variants = [[forms0, rds0, '']];
  const cut = (re, tag) => variants.push([forms0.map(f => f.replace(re, '')), rds0.map(r => r.replace(re, '')), tag]);
  cut(/^[おご御]/, '去お/ご'); cut(/する$/, '去する'); cut(/[にと]$/, '去に/と');
  for (const [forms, rds, tag] of variants) {
    const byR = rds.flatMap(r => byReading.get(r) || []);
    for (const f of forms) {
      const both = (byForm.get(f) || []).filter(i => byR.includes(i));
      if (both.length) return [both, '汉字+读音' + tag];
    }
    if (forms.every(isKana) && byR.length) {
      // 假名词：优先没有汉字写法的词条（ああ 不要配到 亜阿）
      const plain = byR.filter(i => !formsOf(entries[i][1]).length);
      return [plain.length ? plain : byR, '假名词按读音' + tag];
    }
    // 只按汉字：只限纯汉字的写法；带假名词尾的（帰す かえす / 帰す きす）读音不同就是不同的词
    for (const f of forms) { const x = byForm.get(f); if (x && x.length && /^[一-鿿々]+$/.test(f)) return [x, '只按汉字' + tag]; }
  }
  const byR = rds0.flatMap(r => byReading.get(r) || []);
  if (byR.length === 1) return [byR, '读音唯一'];
  return [null, ''];
}

const dict = [];
const seen = new Map();   // 写法|读音 -> 词条
const missing = [];
const followed = [];   // 跟了参见的
let dupRows = 0;
LEVELS.forEach(([file, name, lv], k) => {
  const rows = parseCsv(fs.readFileSync(path.join(SRC, 'jlpt', file + '.csv'), 'utf8')).slice(1).filter(r => r.length >= 3);
  for (const [expr, reading, meaning] of rows) {
    const forms = [...new Set(expr.split(/[,、;；]/).map(clean).filter(Boolean))];
    const rds = [...new Set((reading || expr).split(/[,、;；]/).map(clean).filter(Boolean))];
    if (!forms.length) continue;
    const key = forms[0] + '|' + kata2hira(rds[0] || forms[0]);
    if (seen.has(key)) { dupRows++; continue; }   // 低级别先读，同一个词取最低级别
    const [hit, kind] = match(forms, rds.map(kata2hira));
    how[kind || '没对上'] = (how[kind || '没对上'] || 0) + 1;
    const e = { w: forms[0] };
    if (forms.length > 1) e.alt = forms.slice(1);
    if (rds[0] && rds[0] !== forms[0]) e.r = rds.join('・');
    if (hit) {
      let P = hit.map(i => parseEntry(entries[i][1]));
      // 只有"→さっきゅう""→ほお（頬）"这种参见的，跟过去：同读音、优先同汉字写法的词条
      if (P.every(p => p.senses.every(s => /^→/.test(s.cn)))) {
        const ref = (P.flatMap(p => p.senses)[0] || { cn: '' }).cn.match(/^→([^（(，；\s]+)(?:[（(]([^）)]+)[）)])?/);
        if (ref) {
          const cand = byReading.get(kata2hira(ref[1])) || [];
          const want = ref[2] ? [ref[2]] : forms;
          const same = cand.filter(i => formsOf(entries[i][1]).some(f => want.includes(f)));
          const to = same.length ? same : cand.length === 1 ? cand : [];
          if (to.length) { P = to.map(i => parseEntry(entries[i][1])); followed.push(forms[0] + '→' + ref[1]); }
        }
      }
      const s = pickSenses(P.flatMap(p => p.senses));
      e.how = kind;
      const phr = P.flatMap(p => p.phrases).slice(0, MAX_PHRASE);
      if (s.length) e.s = s;
      if (phr.length) e.phr = phr;
    }
    if (!e.s) { e.en = meaning.trim(); missing.push(forms[0]); }
    e.lv = lv;
    e.bk = [k];
    seen.set(key, e);
    dict.push(e);
  }
});

// 总词典按读音排（五十音，片假名当平假名排）
const sortKey = e => kata2hira(e.r || e.w);
dict.sort((a, b) => sortKey(a).localeCompare(sortKey(b), 'ja') || a.w.localeCompare(b.w, 'ja'));
const idOf = new Map(dict.map((e, i) => [e, i]));
const books = LEVELS.map(([file, name], k) => {
  const ws = dict.filter(e => e.bk.includes(k));
  return { id: k, tag: file, name, count: ws.length, words: ws.map(e => idOf.get(e)) };
});

// 不太稳的匹配方式抽几个出来看
for (const k of ['只按汉字', '读音唯一']) {
  const xs = dict.filter(e => e.how === k);
  console.log(`[${k}] ${xs.length} 个，如：${xs.filter((_, i) => i % Math.ceil(xs.length / 12) === 0).map(e => `${e.w}(${e.r || ''})=${e.s ? e.s[0].cn.slice(0, 12) : '-'}`).join('  ')}`);
}
for (const e of dict) delete e.how;
fs.mkdirSync(OUT, { recursive: true });
fs.writeFileSync(path.join(OUT, 'dict.json'), '[\n' + dict.map(e => JSON.stringify(e)).join(',\n') + '\n]\n');
fs.writeFileSync(path.join(OUT, 'books.json'), '[\n' + books.map(b => JSON.stringify(b)).join(',\n') + '\n]\n');

// ---------- 报告 ----------
const texts = e => [e.w, ...(e.alt || []), e.r || '', e.en || '',
  ...(e.s || []).flatMap(x => [x.lb || '', x.cn, ...(x.ex || [])]),
  ...(e.phr || []).flatMap(x => [x.w, x.cn, ...(x.ex || [])])];
const bytes = e => Buffer.byteLength(texts(e).join(''));
const kb = n => (n / 1024).toFixed(0) + 'KB';
const pct = (a, b) => (a / b * 100).toFixed(0) + '%';
console.log(`小学馆 ${entries.length} 条（拆开粘连 ${glued} 条）；JLPT 词表重复的行 ${dupRows}`);
console.log(`总词典 ${dict.length} 词，正文约 ${kb(dict.reduce((s, e) => s + bytes(e), 0))}（未压缩）`);
console.log('书    词数   小学馆有   有例句   有惯用句   正文');
for (const b of books) {
  const es = b.words.map(i => dict[i]);
  const cols = [es.filter(e => e.s).length, es.filter(e => (e.s || []).some(x => x.ex)).length, es.filter(e => e.phr).length].map(v => pct(v, b.count).padStart(8)).join(' ');
  console.log(`${b.name.padEnd(4)}${String(b.count).padStart(6)} ${cols} ${kb(es.reduce((s, e) => s + bytes(e), 0)).padStart(8)}`);
}
console.log('匹配方式', JSON.stringify(how));
console.log(`小学馆里没有、用英文释义的 ${missing.length} 个：${missing.join(' ')}`);
console.log(`跟了参见（→）的 ${followed.length} 个：${followed.join(' ')}`);
const stillRef = dict.filter(e => (e.s || []).some(x => /^→/.test(x.cn)));
console.log(`义项里还有参见的 ${stillRef.length} 个，如：${stillRef.slice(0, 15).map(e => e.w + '(' + e.s.find(x => /^→/.test(x.cn)).cn + ')').join(' ')}`);
// 字库：GB2312 以外的字（日文新字体汉字等）
const gb = new Set();
const dec = new TextDecoder('gbk');
for (let a = 0xA1; a <= 0xF7; a++) for (let b = 0xA1; b <= 0xFE; b++) {
  if (a >= 0xAA && a <= 0xAF) continue;
  const ch = dec.decode(Uint8Array.of(a, b));
  if (ch.length === 1 && ch !== '�') gb.add(ch);
}
const out = new Map();
for (const e of dict) for (const t of texts(e)) for (const ch of t) if (ch.charCodeAt(0) > 127 && !gb.has(ch)) out.set(ch, (out.get(ch) || 0) + 1);
const han = [...out].filter(([c]) => /[㐀-鿿豈-﫿]/.test(c)).sort((a, b) => b[1] - a[1]);
const oth = [...out].filter(([c]) => !/[㐀-鿿豈-﫿]/.test(c)).sort((a, b) => b[1] - a[1]);
console.log(`GB2312 以外的汉字 ${han.length} 个：${han.slice(0, 50).map(([c, n]) => c + n).join(' ')}`);
console.log(`GB2312 以外的其他字符 ${oth.length} 个：${oth.slice(0, 40).map(([c, n]) => c + n).join(' ')}`);
// 拼音没去干净的
const leftPy = dict.filter(e => (e.s || []).some(x => /[āáǎàēéěèīíǐìōóǒòūúǔùǖǘǚǜ]/.test(x.cn + (x.ex ? x.ex[1] : ''))));
console.log(`中文里还有拼音的 ${leftPy.length} 词，如：${leftPy.slice(0, 8).map(e => e.w).join(' ')}`);
console.log('输出：data/books_ja/dict.json、books.json');
