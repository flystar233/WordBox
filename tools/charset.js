// 字库字符表：GB2312 + JIS X 0208 + ASCII + 词库里实际用到的其他字（音标、£½、生僻字）
// 用法：node tools/charset.js（先跑 wordbook.js、jpbook.js 生成词库）
// 输出：data/font/charset.txt，所有字符按码位排成一行、没有分隔符，直接给 lv_font_conv 的 --symbols 用
// 为什么两套都要：英语、日语词书的释义都是简体中文，JIS X 0208 没有们、这、说、为这些简体字；
// 日文例句又用新字体汉字（気、見、売），GB2312 没有。两套只重合 3331 个汉字
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..');
const OUT = path.join(root, 'data', 'font');

// 按 EUC 编码把区位表整个解一遍：GB2312 用 gbk 解码器的 A1～F7 区，JIS X 0208 用 euc-jp 的 A1～F4 区
function table(enc, rowHi) {
  const dec = new TextDecoder(enc);
  const s = new Set();
  for (let a = 0xA1; a <= rowHi; a++) for (let b = 0xA1; b <= 0xFE; b++) {
    const ch = dec.decode(Uint8Array.of(a, b));
    if (ch.length === 1 && ch !== '�') s.add(ch);
  }
  return s;
}
const gb = table('gbk', 0xF7);
const jis = table('euc-jp', 0xF4);
const ascii = new Set(Array.from({ length: 95 }, (_, i) => String.fromCharCode(32 + i)));

// 词库里用到、两套都没有的字
const used = new Map();
const walk = v => {
  if (typeof v === 'string') { for (const c of v) used.set(c, (used.get(c) || 0) + 1); }
  else if (Array.isArray(v)) v.forEach(walk);
  else if (v && typeof v === 'object') Object.values(v).forEach(walk);
};
const SRC = ['data/books/dict.json', 'data/books/resemble.json', 'data/books_ja/dict.json', 'data/books_phrase/dict.json'];
for (const f of SRC) walk(JSON.parse(fs.readFileSync(path.join(root, f), 'utf8')));
const base = new Set([...ascii, ...gb, ...jis]);
// 看不见的字符：空白（除了普通空格）、零宽字符（U+200B～200F）、行 / 段分隔符（U+2028、2029）、BOM（U+FEFF）
const invisible = c => { const k = c.codePointAt(0); return c !== " " && (/\s/.test(c) || (k >= 0x200B && k <= 0x200F) || k === 0x2028 || k === 0x2029 || k === 0xFEFF); };
const extra = [...used.keys()].filter(c => !base.has(c) && !invisible(c) && c !== '\n');
const bad = [...used.keys()].filter(c => invisible(c) && c !== '\n' && !base.has(c));   // 全角空格在 GB2312 里，不算
const pua = [...used.keys()].filter(c => { const k = c.codePointAt(0); return k >= 0xE000 && k <= 0xF8FF; });
if (pua.length) throw new Error('词库里有私用区字符，屏上显示不了，要在生成词库时换掉：' + pua.map(c => 'U+' + c.codePointAt(0).toString(16).toUpperCase()).join(' '));

const all = [...new Set([...base, ...extra])].sort((a, b) => a.codePointAt(0) - b.codePointAt(0));
fs.mkdirSync(OUT, { recursive: true });
fs.writeFileSync(path.join(OUT, 'charset.txt'), all.join(''));

// ---------- 报告 ----------
const isHan = c => /[㐀-鿿豈-﫿]/.test(c);
const han = s => [...s].filter(isHan).length;
const both = [...gb].filter(c => jis.has(c));
console.log(`GB2312 ${gb.size} 字（汉字 ${han(gb)}），JIS X 0208 ${jis.size} 字（汉字 ${han(jis)}），两套重合 ${both.length}（汉字 ${han(both)}）`);
const show = c => (/[\p{L}\p{N}\p{P}\p{S}]/u.test(c) ? c : 'U+' + c.codePointAt(0).toString(16).toUpperCase().padStart(4, '0'));
console.log(`词库里两套都没有、另外加的 ${extra.length} 个：${extra.sort((a, b) => used.get(b) - used.get(a)).map(show).join(' ')}`);
if (bad.length) console.log(`词库里有看不见的字符，要在生成词库时去掉：${bad.map(c => 'U+' + c.codePointAt(0).toString(16).toUpperCase().padStart(4, '0') + '×' + used.get(c)).join(' ')}`);
const usedSet = [...used.keys()].filter(c => c.charCodeAt(0) > 127);
console.log(`词库实际用到的非 ASCII 字符 ${usedSet.length} 个（汉字 ${han(usedSet)}）`);
console.log(`字库合计 ${all.length} 字（汉字 ${han(all)}），比只用 GB2312 多 ${all.length - gb.size - ascii.size} 字`);
console.log('输出：data/font/charset.txt');
