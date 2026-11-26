// 按考试词表把词库分成几本书：一份去重的总词典 + 每本书一张词号表
// 用法：node tools/wordbook.js
// 输入（data/src/，原始数据，不改）：
//   ecdict/ecdict.csv、wordroot.txt、resemble.txt、LICENSE   ECDICT（MIT），github.com/skywind3000/ECDICT：词表、音标、中文释义、词形、词频
//   collins/cobuild.mdx                                     柯林斯 COBUILD 高阶英汉双解（商业词典，只能自用，不能分发）：义项、英文释义、中英例句、短语
//   longman/communication3000.txt                           朗文交际 3000 词，一行一个词（只用词表）
//   ECDICT 的英文释义（definition 字段）抄自 WordNet，不用
// 输出（data/books/）：
//   dict.json      总词典，一行一个词条，按字母排，行号就是词号（从 0 起）
//   books.json     每本书：名字、词数、词号表（按当代词频从高到低排，先背常用的）
//   resemble.json  近义词辨析（词条里的 sim 指向这里）
// 词条字段：
//   w 单词  ph 音标（统一成标准 IPA）  cn 中文释义（ECDICT，整个词的一串，单词页用）
//   s 义项（柯林斯，最多 MAX_SENSE 个：先每种词性各取第一个，有剩再按原顺序补；中文括号统一全角）：{p 词性, cn 中文短释义, en 英文整句释义, ex [英文例句, 中文翻译]}
//   phr 短语（柯林斯里词性是 PHRASE 的义项，取前 MAX_PHRASE 个）：{w 短语, cn, ex}
//   fm 词形变化 {p 过去式, d 过去分词, i 现在分词, 3 三单, s 复数, r 比较级, t 最高级}
//   frq 当代语料库词频序（0 = 没排进；书里的词按它排，一样的再按 BNC 词频序，BNC 不输出）
//   root 词根词缀 [[词根, 意思]]  sim 近义词辨析组号  bk 收在哪几本书
const fs = require('fs');
const path = require('path');
const { readMdx } = require('./mdx');

const root = path.resolve(__dirname, '..');
const SRC = path.join(root, 'data', 'src');
const OUT = path.join(root, 'data', 'books');

// [tag, 书名, 词表文件]：没有词表文件的用 ECDICT 的 tag 字段；有的从 data/src/ 下的文件读，
// 一行一个词，可以带分组（词<TAB>分组，比如牛津的 A1～B2），# 开头的是注释
const BOOKS = [
  ['zk', '中考'], ['gk', '高考'], ['cet4', '四级'], ['cet6', '六级'],
  ['ky', '考研'], ['toefl', '托福'], ['ielts', '雅思'], ['gre', 'GRE'],
  ['lc3000', '朗文3000', 'longman/communication3000.txt'],
  ['ox3000', '牛津3000', 'oxford/oxford3000.txt'],
];
const MAX_SENSE = 3;    // 每词留几个义项（柯林斯按常用程度排）
const MAX_PHRASE = 3;   // 每词留几个短语

// ---------- ECDICT ----------
// CSV：字段可带引号，引号里 "" 是一个引号；释义里的换行是字面的反斜杠 n
function parseCsv(text) {
  const out = [];
  let i = 0;
  const n = text.length;
  while (i < n) {
    const row = [];
    for (;;) {
      let v = '';
      if (text[i] === '"') {
        i++;
        for (;;) {
          const j = text.indexOf('"', i);
          v += text.slice(i, j);
          i = j + 1;
          if (text[i] === '"') { v += '"'; i++; } else break;
        }
      } else {
        let j = i;
        while (j < n && text[j] !== ',' && text[j] !== '\n' && text[j] !== '\r') j++;
        v = text.slice(i, j);
        i = j;
      }
      row.push(v);
      if (text[i] === ',') { i++; continue; }
      if (text[i] === '\r') i++;
      if (text[i] === '\n') i++;
      break;
    }
    out.push(row);
  }
  return out;
}
const BS_N = String.fromCharCode(92) + 'n';
const BS_R = String.fromCharCode(92) + 'r';
const lines = s => (s ? s.split(BS_N).map(x => x.split(BS_R).join('').trim()).filter(Boolean) : []);

const csv = parseCsv(fs.readFileSync(path.join(SRC, 'ecdict', 'ecdict.csv'), 'utf8'));
const head = csv.shift();
const col = Object.fromEntries(head.map((h, k) => [h, k]));
const TAGSET = new Set(BOOKS.map(b => b[0]));
const rowOf = new Map();
const lowerRow = new Map();   // ECDICT 一个词只有一行，不分大小写（polish 和 Polish 是同一行 Polish）
for (const r of csv) {
  if (r.length < 10) continue;
  if (!rowOf.has(r[col.word])) rowOf.set(r[col.word], r);
  const k = r[col.word].toLowerCase();
  if (!lowerRow.has(k)) lowerRow.set(k, r);
}

// ---------- 柯林斯双解 ----------
const ENT = { nbsp: ' ', amp: '&', lt: '<', gt: '>', quot: '"', apos: "'" };
const strip = s => s.replace(/<[^>]+>/g, '')
  .replace(/&#(\d+);/g, (m, d) => String.fromCharCode(+d))
  .replace(/&(\w+);/g, (m, k) => ENT[k] || m)
  .replace(/\s+/g, ' ').trim();
// 例句：语料里截出来的半句，前后带 ...；前面的换成 …，后面的去掉补句号
const cleanEx = s => {
  s = s.replace(/^\.\.\.\s*/, '…').replace(/\s*\.\.\.$/, '');
  return /[.!?…'"”’)]$/.test(s) ? s : s + '.';
};
// 词性简写：柯林斯的词性代码很细（N-COUNT、ADV-BRD-NEG…），屏上只要大类
const POS = [
  [/^PHRASAL VERB/, 'phr v'], [/^PHR-MODAL/, 'modal'], [/^PHR/, 'phrase'], [/^(VERB|V-)/, 'v'], [/^N-|^NOUN/, 'n'],
  [/^ADJ|^COLOUR/, 'adj'], [/^ADV|^NEG/, 'adv'], [/^PREP/, 'prep'], [/^CONJ/, 'conj'], [/^PRON/, 'pron'],
  [/^(PRE)?DET/, 'det'], [/^(NUM|ORD|FRACTION)/, 'num'], [/^EXCLAM/, 'int'], [/^CONVENTION/, 'conv'], [/^QUANT/, 'quant'],
  [/^QUEST/, 'wh'], [/^MODAL/, 'modal'], [/^AUX/, 'aux'], [/^PREFIX/, 'prefix'], [/^SUFFIX|^COMB/, 'suffix'],
];
const shortPos = p => (POS.find(([re]) => re.test(p)) || [null, p.toLowerCase()])[1];

function parseCollins(html) {
  const senses = [], phrases = [], see = [];
  for (const blk of html.split('<div class="collins_en_cn">').slice(1)) {
    const cap = (blk.match(/<div class="caption">([\s\S]*?)<\/div>\s*(?:<ul>|$)/) || [])[1] || blk;
    const st = strip((cap.match(/<span class="st"[^>]*>([\s\S]*?)<\/span>/) || [])[1] || '');
    if (/^See also/i.test(st)) { see.push(...[...blk.matchAll(/entry:\/\/([^"]+)/g)].map(m => m[1])); continue; }
    const cn = strip((cap.match(/<span class="text_blue">([\s\S]*?)<\/span>/) || [])[1] || '');
    const enHtml = cap.replace(/^[\s\S]*?<span class="text_blue">[\s\S]*?<\/span>/, '').replace(/<span ><div\s+id="word_gram[\s\S]*$/, '');
    const en = strip(enHtml);
    const m = blk.match(/<li[^>]*>\s*<p>([\s\S]*?)<\/p>\s*<p>([\s\S]*?)<\/p>/);
    const ex = m ? [cleanEx(strip(m[1])), strip(m[2])] : undefined;
    // 词性栏是"英文代码 + 中文"，中间有时是 tab、有时是空格；取前面的英文代码
    const pos = (st.match(/^[A-Za-z][A-Za-z0-9\-/ ]*?(?=\s*[一-鿿]|$)/) || [''])[0].trim().toUpperCase();
    // 没有中文短释义的：美式拼写跳转（aluminum →see: aluminium）记下链接，用法说明（比如 a 的第一条）不算义项
    if (!cn) { see.push(...[...blk.matchAll(/entry:\/\/([^"]+)/g)].map(x => x[1])); continue; }
    if (/^PHRASE/.test(pos)) {
      const w = [...enHtml.matchAll(/<b>([\s\S]*?)<\/b>/g)].map(x => strip(x[1])).filter(Boolean);
      phrases.push({ w: [...new Set(w)].join(' / '), cn, ex });
    } else {
      const bold = (enHtml.match(/<b>([\s\S]*?)<\/b>/) || [])[1];
      senses.push({ p: shortPos(pos), cn, en, ex, bold: bold ? strip(bold) : undefined });
    }
  }
  return { senses, phrases, see };
}

const collins = new Map();   // 小写词头 -> [[原词头, html]]
for (const [k, h] of readMdx(path.join(SRC, 'collins', 'cobuild.mdx')).entries) {
  const key = k.toLowerCase();
  if (!collins.has(key)) collins.set(key, []);
  collins.get(key).push([k, h]);
}
// ---------- 拼写变体 / 派生词判断 ----------
// 柯林斯的跳转（→see:）有两种：拼写变体（color → colour）可以跟；派生词（civility → civil）跟了就是别的词的义项，不能跟
const lev = (a, b) => {
  const d = Array.from({ length: a.length + 1 }, (_, i) => [i]);
  for (let j = 1; j <= b.length; j++) d[0][j] = j;
  for (let i = 1; i <= a.length; i++) for (let j = 1; j <= b.length; j++) {
    d[i][j] = Math.min(d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] === b[j - 1] ? 0 : 1));
  }
  return d[a.length][b.length];
};
// 英美拼写归一：colour/color、centre/center、analyse/analyze、manoeuvre/maneuver、sulphur/sulfur、plough/plow、gramme/gram
const usSpell = s => s.toLowerCase().replace(/[^a-z]/g, '')
  .replace(/draught/g, 'draft').replace(/oeu/g, 'eu').replace(/ae/g, 'e').replace(/our/g, 'or').replace(/ph/g, 'f')
  .replace(/ough$/, 'ow').replace(/mme$/, 'm').replace(/([^aeiou])re$/, '$1er')
  .replace(/is(e|ed|es|ing|er|ation)$/, 'iz$1').replace(/ys(e|ed|es|ing)$/, 'yz$1').replace(/ll/g, 'l');
const SUFFIX = ['ly', 'ally', 'ity', 'ness', 'ment', 'ion', 'ation', 'al', 'er', 'ful', 'less', 'ive'];
// w 是不是 t 加派生后缀来的：civil+ity、dreadful+ly、pure→purity、stable→stability
const isDerived = (w, t) => {
  w = w.toLowerCase(); t = t.toLowerCase();
  const bases = [t, t.replace(/e$/, ''), t.replace(/y$/, 'i'), t.replace(/ble$/, 'bil')];
  return SUFFIX.some(s => bases.some(b => b !== w && w === b + s));
};
const SAME_WORD = [['ok', 'okay'], ['gaol', 'jail']];   // 规则判断不了的拼写变体
const DIFF_WORD = [['duly', 'dully']];                   // 规则看着像变体、其实是两个词
const pairIs = (a, b, list) => list.some(([x, y]) => (a === x && b === y) || (a === y && b === x));
// 拼写变体（可以合并成一条）：归一后相同、只差 1 个字母、或在白名单里
function isVariant(a, b) {
  const x = a.toLowerCase(), y = b.toLowerCase();
  if (x === y) return true;
  if (pairIs(x, y, SAME_WORD)) return true;
  if (pairIs(x, y, DIFF_WORD) || x.includes('.') !== y.includes('.')) return false;   // no. 是缩写，不是 no
  if (isDerived(x, y) || isDerived(y, x)) return false;
  if (usSpell(x) === usSpell(y)) return true;
  return Math.min(x.length, y.length) >= 4 && lev(x, y) <= 1;
}
// 跳转能不能跟：拼写变体；跳到含本词的短语（dispose → dispose of、dioxide → carbon dioxide）；
// 或者差 2 个字母以内的相关词（data/datum、pence/penny，内容通用，但不合并）
function canFollow(a, b) {
  const x = a.toLowerCase(), y = b.toLowerCase();
  if (isVariant(x, y)) return true;
  if (y.split(/[\s_-]+/).includes(x)) return true;
  if (isDerived(x, y) || isDerived(y, x)) return false;
  return Math.min(x.length, y.length) >= 4 && lev(x, y) <= 2;
}

// 同一词头大小写不同的几条（a 和 A）：先用大小写完全一致的；只有跳转的，是拼写变体才跟一次
const rejected = [];   // [词, 指向的词]：派生词跳转 / 内容其实是别的词，不用
const caseFallback = [];   // 用了大写词头内容的小写词
const CAP_OTHER = new Set(['count', 'guide', 'gulf', 'march', 'may', 'me', 'orient', 'pin', 'place', 'polish', 'pop',
  'prohibition', 'ram', 'restoration', 'sad', 'scout', 'us', 'wasp']);
function lookup(w, hop = 0) {
  const all = collins.get(w.toLowerCase());
  if (!all) return null;
  const exact = all.filter(([k]) => k === w);
  // 大写的词没有完全一致的词头时，不用小写词头的内容（China 不能用 china 瓷器）
  // 小写的词只有大写词头时，多数是同一个词（celsius、internet、cancer、east），可以用；
  // CAP_OTHER 里的是转制版丢了小写词头、只剩大写的另一个词（polish 擦亮 / Polish 波兰的，may / May 五月），不用
  const cand = exact.length ? exact : w !== w.toLowerCase() ? all.filter(([k]) => k !== k.toLowerCase()) : all;
  if (!exact.length && w === w.toLowerCase() && hop === 0) caseFallback.push(w);
  if (!cand.length || (!exact.length && CAP_OTHER.has(w))) return null;
  const P = cand.map(([, h]) => parseCollins(h));
  const r = { senses: P.flatMap(p => p.senses), phrases: P.flatMap(p => p.phrases) };
  // 转制版有的派生词直接抄了词根的内容（dreadfully 下面是 dreadful 的义项）：看第一个义项释义里加粗的词
  const bold = r.senses.length ? r.senses[0].bold : null;
  if (bold && bold.toLowerCase() !== w.toLowerCase() && isDerived(w, bold)) { rejected.push([w, bold]); return null; }
  if (!r.senses.length && !r.phrases.length && hop === 0) {
    for (const t of P.flatMap(p => p.see)) {
      if (!canFollow(w, t)) { rejected.push([w, t]); continue; }
      const x = lookup(t, 1);
      if (x) return x;
    }
  }
  return r.senses.length || r.phrases.length ? r : null;
}

// ---------- 收哪些词 ----------
// 柯林斯里有没有这个词头（大小写完全一致）自己的义项：不算跳转、不算抄了别的词的内容，
// 也不算"（child 的复数）"这种只说明是哪个词的变形的
const FORM_NOTE = /的.{0,8}(复数|过去式|过去分词|现在分词|第三人称|第一人称|比较级|最高级)/;
const ownSenses = w => (collins.get(w.toLowerCase()) || []).some(([k, h]) => {
  if (k !== w) return false;
  const p = parseCollins(h);
  const bold = p.senses.length ? p.senses[0].bold : null;
  if (bold && bold.toLowerCase() !== w.toLowerCase() && isDerived(w, bold)) return false;
  return p.phrases.length || p.senses.some(s => !(!s.p && FORM_NOTE.test(s.cn)));
});
// 词头大小写：ECDICT 把 polish/Polish、pole/Pole、core/CORE 存成一行，用的是大写那个。
// 柯林斯有小写词头、却没有这个大写词头的，用小写（FAX → fax、AM → am、North → north）；
// 两个都有的保留大写。规则判断不了的：TO_LOWER 考试词表要的是常用的小写词；KEEP_CASE 柯林斯没收专有名词，但不能用小写的 china 瓷器、god 神
const TO_LOWER = new Set(['Pole', 'Polish', 'North', 'AM', 'APP']);
const KEEP_CASE = new Set(['China', 'God']);
const caseFixed = [];
const headOf = w => {
  const lw = w.toLowerCase();
  if (w === lw || KEEP_CASE.has(w)) return w;
  if (!TO_LOWER.has(w) && (!ownSenses(lw) || ownSenses(w))) return w;
  caseFixed.push([w, lw]);
  return lw;
};
// 词表里混了变形词（托福、雅思尤其多，如 accidents、accompanying）：exchange 里 0: 标了原形，换成原形收。
// 柯林斯里本身是独立词条的不换：number 不换成 numb，evening、meeting、best、used、interested 也一样
const lemmaOf = r => {
  const w = r[col.word];
  const m = (r[col.exchange] || '').match(/(?:^|\/)0:([^/]+)/);
  if (!m || m[1] === w || !rowOf.has(m[1])) return null;
  return ownSenses(w) || ownSenses(w.toLowerCase()) ? null : m[1];
};
const tagsOf = new Map();   // 收进词典的词 -> 它属于的书的 tag
const merged = [];          // [变形词, 原形]
const kept = [];            // 有原形、但柯林斯里是独立词条，不换的
const addWord = (r, tag) => {
  const lem = lemmaOf(r);
  if (lem) merged.push([r[col.word], lem]);
  else if (/(?:^|\/)0:/.test(r[col.exchange] || '')) kept.push(r[col.word]);
  const src = lem ? rowOf.get(lem) : r;
  const w = headOf(src[col.word]);
  if (!rowOf.has(w)) rowOf.set(w, src);
  if (!tagsOf.has(w)) tagsOf.set(w, new Set());
  tagsOf.get(w).add(tag);
  return w;
};
for (const r of csv) {
  if (r.length < 10) continue;
  for (const t of (r[col.tag] || '').split(' ')) if (TAGSET.has(t)) addWord(r, t);
}
// 自带词表文件的书：弯引号换直引号，大小写不敏感地查 ECDICT
const listMiss = [];
const groupsOf = new Map();   // tag -> { names: [分组名，按出现顺序], of: Map(词头 -> 分组序号，取最小) }
for (const [tag, name, file] of BOOKS) {
  if (!file) continue;
  const g = { names: [], of: new Map() };
  const lines = fs.readFileSync(path.join(SRC, file), 'utf8').split(/\r?\n/)
    .map(x => x.replace(/[‘’]/g, "'").trim()).filter(x => x && !x.startsWith('===') && !x.startsWith('#'));
  for (const line of lines) {
    const [x, grp] = line.split('\t').map(s => s.trim());
    const r = rowOf.get(x) || lowerRow.get(x.toLowerCase());
    if (!r) { listMiss.push(name + ':' + x); continue; }
    const w = addWord(r, tag);
    if (!grp) continue;
    if (!g.names.includes(grp)) g.names.push(grp);
    const gi = g.names.indexOf(grp);
    if (!g.of.has(w) || gi < g.of.get(w)) g.of.set(w, gi);
  }
  if (g.names.length) groupsOf.set(tag, g);
}

// ---------- 词根、近义词辨析 ----------
const rootOf = new Map();
const roots = JSON.parse(fs.readFileSync(path.join(SRC, 'ecdict', 'wordroot.txt'), 'utf8'));
for (const [r, v] of Object.entries(roots)) {
  for (const w of v.example || []) {
    if (!rootOf.has(w)) rootOf.set(w, []);
    rootOf.get(w).push([r, v.meaning || '']);
  }
}
const resemble = [];
const simOf = new Map();
for (const blk of fs.readFileSync(path.join(SRC, 'ecdict', 'resemble.txt'), 'utf8').split(/^%/m).slice(1)) {
  const [first, ...rest] = blk.split('\n');
  const words = first.split(',').map(s => s.trim()).filter(Boolean);
  const g = resemble.length;
  // 原文里混着不换行空格（U+00A0）和 \r，换成普通空格、去掉 \r，免得字库要多收一个看不见的字
  resemble.push({ words, text: rest.join('\n').replace(/ /g, ' ').replace(/\r/g, '').trim() });
  for (const w of words) {
    if (!simOf.has(w)) simOf.set(w, []);
    simOf.get(w).push(g);
  }
}

// ---------- 清洗 ----------
// 音标：ECDICT 混进了长得像的西里尔 / 希腊字母，重音用的是撇号
const PH_MAP = { 'ә': 'ə', 'є': 'ɛ', 'ε': 'ɛ', "'": 'ˈ', ',': 'ˌ', ':': 'ː', 'ɡ': 'g' };
const cleanPh = s => [...s].map(c => PH_MAP[c] || c).join('').trim();

const CN_POS = { 'a.': 'adj.', 'ad.': 'adv.' };
function cleanCn(tr) {
  const all = lines(tr).map(l => l.replace(/^([a-z]+\.)\s*/, (m, p) => (CN_POS[p] || p) + ' '));
  const keep = all.filter(l => !/^\[/.test(l) && !/的(过去式|过去分词|现在分词|复数|第三人称|比较级|最高级)/.test(l));
  if (keep.length) return keep;
  // 只有专业行 / 变形说明的词，留第一行，去掉方括号标签
  return all.slice(0, 1).map(l => l.replace(/^\[[^\]]*\]\s*/, ''));
}

const FM_KEYS = ['p', 'd', 'i', '3', 's', 'r', 't'];
function forms(x) {
  const o = {};
  for (const kv of x.split('/')) {
    const [k, v] = kv.split(':');
    if (FM_KEYS.includes(k) && v) o[k] = v;
  }
  return Object.keys(o).length ? o : undefined;
}

// 选义项：先每种词性各取第一个（abstract 的 adj、n、v 各一个），名额有剩再按柯林斯原顺序补满；输出保持柯林斯原顺序
function pickSenses(all) {
  const take = new Set(), seen = new Set();
  all.forEach((x, k) => { if (take.size < MAX_SENSE && !seen.has(x.p)) { seen.add(x.p); take.add(k); } });
  all.forEach((x, k) => { if (take.size < MAX_SENSE) take.add(k); });
  return all.filter((x, k) => take.has(k)).map(({ bold, ...x }) => x);
}

// 中文里的半角括号统一成全角（柯林斯常见"（名词)"这种混用）
const fullParen = s => s.replace(/\(/g, '（').replace(/\)/g, '）');
function fullParenEntry(e) {
  e.cn = e.cn.map(fullParen);
  for (const x of [...(e.s || []), ...(e.phr || [])]) {
    x.cn = fullParen(x.cn);
    if (x.ex) x.ex[1] = fullParen(x.ex[1]);
  }
}

// ---------- 组装 ----------
const num = v => +v || 0;
let dict = [...tagsOf.keys()].map(w => {
  const r = rowOf.get(w);
  // 词组没音标：拿组成它的每个词的音标拼起来
  let ph = cleanPh(r[col.phonetic]);
  if (!ph && w.includes(' ')) {
    const parts = w.split(' ').map(x => rowOf.get(x) || rowOf.get(x.toLowerCase()));
    if (parts.every(p => p && p[col.phonetic])) ph = parts.map(p => cleanPh(p[col.phonetic])).join(' ');
  }
  const c = lookup(w);
  if (c) c.senses = pickSenses(c.senses);
  const tags = [...tagsOf.get(w)];
  const e = {
    w,
    ph,
    cn: cleanCn(r[col.translation]),
    s: c && c.senses.length ? c.senses : undefined,
    phr: c && c.phrases.length ? c.phrases.slice(0, MAX_PHRASE) : undefined,
    fm: forms(r[col.exchange] || ''),
    frq: num(r[col.frq]),
    root: rootOf.get(w),
    sim: simOf.get(w),
    bk: BOOKS.map((b, k) => (tags.includes(b[0]) ? k : -1)).filter(k => k >= 0),
  };
  for (const k of Object.keys(e)) if (e[k] === undefined || e[k] === '') delete e[k];
  for (const x of [...(e.s || []), ...(e.phr || [])]) for (const k of Object.keys(x)) if (x[k] === undefined) delete x[k];
  fullParenEntry(e);
  return e;
});

const freqKey = e => [e.frq || 1e9, num(rowOf.get(e.w)[col.bnc]) || 1e9, e.w.toLowerCase()];
const byFreq = (a, b) => {
  const x = freqKey(a), y = freqKey(b);
  return x[0] - y[0] || x[1] - y[1] || x[2].localeCompare(y[2]);
};

// ---------- 拼写变体合并成一条 ----------
// 两种算同一个词：只差空格 / 连字符（co-operation / cooperation，带点的缩写 no. 除外）；
// 柯林斯义项完全一样且是拼写变体（colour / color、gaol / jail）。four / for 这种归一后相同但内容不同的不合并
const parent = dict.map((_, i) => i);
const find = i => (parent[i] === i ? i : (parent[i] = find(parent[i])));
const groupBy = (keyOf) => {
  const m = new Map();
  dict.forEach((e, i) => { const k = keyOf(e); if (k) { if (!m.has(k)) m.set(k, []); m.get(k).push(i); } });
  return [...m.values()].filter(v => v.length > 1);
};
for (const g of groupBy(e => (e.w.includes('.') ? null : e.w.toLowerCase().replace(/[^a-z0-9]/g, '')))) for (const i of g) parent[find(i)] = find(g[0]);
for (const g of groupBy(e => (e.s ? JSON.stringify(e.s) : null))) {
  for (const i of g.slice(1)) if (isVariant(dict[i].w, dict[g[0]].w)) parent[find(i)] = find(g[0]);
}
// 英美拼写归一后相同、有一边柯林斯里没义项的（traveler 没有、traveller 有），义项比不了，也合并
for (const g of groupBy(e => usSpell(e.w))) {
  for (const i of g) for (const j of g) {
    if (i < j && (!dict[i].s || !dict[j].s) && isVariant(dict[i].w, dict[j].w)) parent[find(j)] = find(i);
  }
}
const comps = new Map();
dict.forEach((e, i) => { const r = find(i); if (!comps.has(r)) comps.set(r, []); comps.get(r).push(e); });
const variants = [];
for (const es of comps.values()) {
  if (es.length < 2) continue;
  // 留更常用的拼法；它缺的内容从别的拼法补
  es.sort(byFreq);
  const [m, ...rest] = es;
  for (const k of ['ph', 's', 'phr', 'fm', 'root', 'sim']) if (!m[k]) { const o = rest.find(x => x[k]); if (o) m[k] = o[k]; }
  m.alt = rest.map(x => x.w);
  m.bk = [...new Set([m.bk, ...rest.map(x => x.bk)].flat())].sort((a, b) => a - b);
  for (const x of rest) x.dropped = true;
  variants.push([m.w, ...m.alt]);
}
dict = dict.filter(e => !e.dropped);
// 字段顺序：alt 放在 w 后面
dict = dict.map(({ w, alt, ...rest }) => (alt ? { w, alt, ...rest } : { w, ...rest }));

// 总词典按字母排（大小写不敏感），id 稳定、好查
dict.sort((a, b) => a.w.toLowerCase().localeCompare(b.w.toLowerCase()) || a.w.localeCompare(b.w));
const idOf = new Map(dict.map((e, k) => [e, k]));
// 带分组的书先按分组排（牛津 A1 → B2），组内按词频；parts 记每组在 words 里的起点和词数
const books = BOOKS.map(([tag, name], k) => {
  const g = groupsOf.get(tag);
  const gOf = e => Math.min(...[e.w, ...(e.alt || [])].map(w => (g.of.has(w) ? g.of.get(w) : 1e9)));
  const ws = dict.filter(e => e.bk.includes(k)).sort((a, b) => (g ? gOf(a) - gOf(b) : 0) || byFreq(a, b));
  const b = { id: k, tag, name, count: ws.length };
  if (g) {
    b.parts = g.names.map((n, i) => {
      const start = ws.findIndex(e => gOf(e) === i);
      return { name: n, start, count: ws.filter(e => gOf(e) === i).length };
    });
  }
  b.words = ws.map(e => idOf.get(e));
  return b;
});

// ---------- 写出 ----------
fs.mkdirSync(OUT, { recursive: true });
fs.writeFileSync(path.join(OUT, 'dict.json'), '[\n' + dict.map(e => JSON.stringify(e)).join(',\n') + '\n]\n');
fs.writeFileSync(path.join(OUT, 'books.json'), '[\n' + books.map(b => JSON.stringify(b)).join(',\n') + '\n]\n');
fs.writeFileSync(path.join(OUT, 'resemble.json'), JSON.stringify(resemble, null, 1) + '\n');

// ---------- 报告 ----------
const texts = e => [e.w, e.ph || '', ...e.cn,
  ...(e.s || []).flatMap(x => [x.cn, x.en, ...(x.ex || [])]),
  ...(e.phr || []).flatMap(x => [x.w, x.cn, ...(x.ex || [])]),
  ...Object.values(e.fm || {})];
const bytes = e => Buffer.byteLength(texts(e).join(''));
const kb = n => (n / 1024).toFixed(0) + 'KB';
const pct = (a, b) => (a / b * 100).toFixed(0) + '%';
const hasEx = e => (e.s || []).some(x => x.ex);
console.log(`总词典 ${dict.length} 词，正文约 ${kb(dict.reduce((s, e) => s + bytes(e), 0))}（未压缩）`);
console.log('书        词数   只在这本   柯林斯有   有例句   有短语   有词根   正文');
for (const b of books) {
  const es = b.words.map(i => dict[i]);
  const only = es.filter(e => e.bk.length === 1).length;
  const col7 = [es.filter(e => e.s || e.phr).length, es.filter(hasEx).length, es.filter(e => e.phr).length, es.filter(e => e.root).length].map(v => pct(v, b.count).padStart(7)).join('  ');
  console.log(`${(b.id + 1 + ' ' + b.name).padEnd(8)}${String(b.count).padStart(6)}  ${String(only).padStart(8)}  ${col7}  ${kb(es.reduce((s, e) => s + bytes(e), 0)).padStart(7)}`);
}
console.log(`${books.length} 本书合计 ${books.reduce((s, b) => s + b.count, 0)} 词次，去重后 ${dict.length}，重复的只存一份`);
console.log(`词表文件里 ECDICT 查不到的 ${listMiss.length} 个：${listMiss.join(' ')}`);
for (const b of books.filter((b, k) => BOOKS[k][2])) {
  const es = b.words.map(i => dict[i]);
  const inOther = es.filter(e => e.bk.length > 1).length;
  const newWords = es.filter(e => e.bk.length === 1);
  console.log(`${b.name}：${b.count} 词，其中 ${inOther} 个别的书里已有，新增 ${newWords.length} 个：${newWords.map(e => e.w).join(' ')}`);
}
console.log(`词表里的变形词换成原形 ${new Set(merged.map(x => x[0])).size} 个，如：${merged.slice(0, 6).map(([a, b]) => a + '→' + b).join(', ')}`);
const odd = [...new Set(merged.filter(([a, b]) => !a.toLowerCase().startsWith(b.toLowerCase().replace(/(e|y)$/, '').slice(0, -1))).map(x => x.join('→')))];
console.log(`  其中不规则的 ${odd.length} 个：${odd.join(' ')}`);
const keptU = [...new Set(kept)];
console.log(`有原形、但柯林斯里是独立词条不换的 ${keptU.length} 个：${keptU.join(' ')}`);
console.log(`词头改成小写 ${new Set(caseFixed.map(x => x[0])).size} 个：${[...new Set(caseFixed.map(x => x[0]))].join(' ')}`);
const cf = [...new Set(caseFallback)];
console.log(`小写词柯林斯里只有大写词头的 ${cf.length} 个，用的：${cf.filter(w => !CAP_OTHER.has(w)).join(' ')}；不用的：${cf.filter(w => CAP_OTHER.has(w)).join(' ')}`);
const capNoC = dict.filter(e => /[A-Z]/.test(e.w) && !e.s && !e.phr).map(e => e.w);
console.log(`大写词头柯林斯里没有的 ${capNoC.length} 个：${capNoC.join(' ')}`);
const noC = dict.filter(e => !e.s && !e.phr);
console.log(`柯林斯里查不到、只有 ECDICT 中文释义的 ${noC.length} 词，如：${noC.slice(0, 10).map(e => e.w).join(', ')}`);
console.log(`拼写变体合并 ${variants.length} 组：${variants.map(v => v.join('/')).join(' ')}`);
console.log(`派生词跳转 / 内容是别的词、不用的 ${rejected.length} 个：${rejected.map(([a, b]) => a + '→' + b).join(' ')}`);
const noPh = dict.filter(e => !e.ph);
console.log(`没有音标的 ${noPh.length} 词，如：${noPh.slice(0, 10).map(e => e.w).join(', ')}`);

// 字库：音标字符、英文里的非 ASCII 字符、GB2312 以外的汉字
const gb = new Set();
const dec = new TextDecoder('gbk');
for (let a = 0xA1; a <= 0xF7; a++) for (let b = 0xA1; b <= 0xFE; b++) {
  if (a >= 0xAA && a <= 0xAF) continue;
  const ch = dec.decode(Uint8Array.of(a, b));
  if (ch.length === 1 && ch !== '�') gb.add(ch);
}
const phChars = new Set(), other = new Map(), hanOut = new Map();
const isHan = ch => /[㐀-鿿豈-﫿]/.test(ch);
for (const e of dict) {
  for (const ch of e.ph || '') if (ch.charCodeAt(0) > 127) phChars.add(ch);
  for (const t of texts(e).slice(2)) for (const ch of t) {
    if (ch.charCodeAt(0) <= 127 || gb.has(ch)) continue;
    const m = isHan(ch) ? hanOut : other;
    m.set(ch, (m.get(ch) || 0) + 1);
  }
}
console.log(`音标用到的非 ASCII 字符：${[...phChars].sort().join(' ')}（${phChars.size} 个）`);
const top = m => [...m].sort((a, b) => b[1] - a[1]).map(([ch, n]) => ch + n).join(' ');
console.log(`GB2312 以外的汉字 ${hanOut.size} 个：${top(hanOut).slice(0, 300)}`);
console.log(`GB2312 以外的其他字符 ${other.size} 个：${top(other).slice(0, 300)}`);
console.log(`近义词辨析 ${resemble.length} 组，涉及本词典 ${dict.filter(e => e.sim).length} 词`);
console.log('输出：data/books/dict.json、books.json、resemble.json');
