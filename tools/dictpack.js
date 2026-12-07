// 把全部单词书打成一个全局词库 + 一份书目录（英语 10 本 + 日语 5 本）
//
//   node tools/dictpack.js
// 输出（本地，不进 git）：
//   firmware/mvp/.pio/local/dict.bin    全局词条：头 20B + (n+1) 个 u32 索引 + 条目
//   firmware/mvp/.pio/local/books.bin   书目录：头 16B + 每本 40B 记录 + 每本的词号数组
//
// dict.bin 头：'WCDT' | ver u8 | lang u8 | u16 rsv | n u32 | crc u32 | index_off u32(=20)
// 每条：[u8 词长][词][u8 音标长][音标][u8 释义长][释义]（释义 = 前两条 cn 用 \n 连）
//
// books.bin 头：'WCKB' | ver u8 | rsv u8 | u16 n | u32 rsv
// 记录 40 字节：tag 8 | name 24 | lang u8 | rsv u8 | rsv u16 | count u32
// 记录之后是 n 本书的词号数组（每本 count 个 u32，指向 dict.bin 的词号），紧接在记录区后面按书顺序排列
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..');
const out = path.join(root, 'firmware', 'mvp', '.pio', 'local');
fs.mkdirSync(out, { recursive: true });

const crcTable = (() => {
    const t = new Uint32Array(256);
    for (let i = 0; i < 256; i++) {
        let c = i;
        for (let k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320 ^ (c >>> 1)) : (c >>> 1);
        t[i] = c >>> 0;
    }
    return t;
})();
const crc32 = buf => {
    let c = 0xFFFFFFFF;
    for (const b of buf) c = crcTable[(c ^ b) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
};

const sources = [
    { dir: 'books', lang: 0 },
    { dir: 'books_ja', lang: 1 },
    { dir: 'books_phrase', lang: 0 },
];

// 1) 全局词条按 (lang, dict 内下标) 拼起来
const entries = [];            // {w, ph, cn}
const books = [];              // {tag, name, lang, words:[global index]}
for (const src of sources) {
    const dict = JSON.parse(fs.readFileSync(path.join(root, 'data', src.dir, 'dict.json'), 'utf8'));
    const bs = JSON.parse(fs.readFileSync(path.join(root, 'data', src.dir, 'books.json'), 'utf8'));
    const base = entries.length;
    for (const e of dict) {
        // 英语书：cn 是字符串数组；日语书：释义在 s[].cn，读音在 r
        let cn = '';
        if (Array.isArray(e.cn)) cn = e.cn.slice(0, 2).join('\n');
        else if (Array.isArray(e.s)) cn = e.s.map(x => x.cn || '').filter(Boolean).slice(0, 2).join('\n');
        else if (typeof e.cn === 'string') cn = e.cn;
        const ph = e.ph || e.r || '';
        entries.push({ w: e.w || '', ph, cn });
    }
    for (const b of bs) {
        books.push({
            tag: b.tag,
            name: b.name || b.tag,
            lang: src.lang,
            words: b.words.map(i => base + i),
        });
    }
}

// 2) dict.bin
const blobs = entries.map(e => {
    const w = Buffer.from(e.w, 'utf8'), p = Buffer.from(e.ph, 'utf8'), c = Buffer.from(e.cn, 'utf8');
    return Buffer.concat([Buffer.from([w.length]), w, Buffer.from([p.length]), p, Buffer.from([c.length]), c]);
});
const n = blobs.length;
const index = Buffer.alloc(4 * (n + 1));
let off = 0;
for (let i = 0; i < n; i++) { index.writeUInt32LE(off, 4 * i); off += blobs[i].length; }
index.writeUInt32LE(off, 4 * n);
const head = Buffer.alloc(20);
head.write('WCDT', 0, 'ascii');
head[4] = 1;
head[5] = 0;
head.writeUInt32LE(n, 8);
head.writeUInt32LE(crc32(Buffer.from(entries.map(e => e.w + '\0').join(''), 'utf8')), 12);
head.writeUInt32LE(20, 16);
const dictBin = Buffer.concat([head, index, ...blobs]);
fs.writeFileSync(path.join(out, 'dict.bin'), dictBin);

// 3) books.bin
const REC = 40;
const bh = Buffer.alloc(16);
bh.write('WCKB', 0, 'ascii');
bh[4] = 1;
bh.writeUInt16LE(books.length, 6);
const recs = Buffer.alloc(REC * books.length);
let wordOff = 16 + REC * books.length;
const arrays = [];
books.forEach((b, i) => {
    const r = Buffer.alloc(REC);
    r.write(b.tag.slice(0, 7), 0, 'ascii');
    r.write(b.name, 8, 24, 'utf8');
    r[32] = b.lang;
    r.writeUInt32LE(b.words.length, 36);
    r.copy(recs, i * REC);
    const arr = Buffer.alloc(4 * b.words.length);
    b.words.forEach((w, k) => arr.writeUInt32LE(w, 4 * k));
    arrays.push(arr);
    // 记录里没地方放偏移，按顺序推算：第 i 本偏移 = 16 + REC*n + Σ(前面各本 count*4)
});
// 记录里加偏移：把 count 后面的 4 字节借用为偏移（r[36] 是 count，偏移放 r[? ]）
// 简化：偏移按顺序算，固件端也一样算，不写进记录
const booksBin = Buffer.concat([bh, recs, ...arrays]);
fs.writeFileSync(path.join(out, 'books.bin'), booksBin);
const chars = new Set();
for (const { w, ph, cn } of entries) for (const ch of w + ph + cn) chars.add(ch);
// 卡片只显示前两个义项，但详解页会显示全部：把词组书剩下的义项和例句也收进字库，
// 否则像 bind up 第三条"沉缅于"里的 缅 会在详解页显示成空白
for (const { dir } of sources) {
    for (const e of JSON.parse(fs.readFileSync(path.join(root, 'data', dir, 'dict.json'), 'utf8'))) {
        for (const x of e.s || []) for (const ch of (x.en || '') + (x.cn || '') + (x.ex || []).join('')) chars.add(ch);
    }
}
for (const { name } of books) for (const ch of name) chars.add(ch);
fs.writeFileSync(path.join(out, 'dict.chars.txt'), [...chars].sort().join(''), 'utf8');
const titleChars = new Set();
for (const { w } of entries) for (const ch of w) titleChars.add(ch);
fs.writeFileSync(path.join(out, 'headwords.chars.txt'), [...titleChars].sort().join(''), 'utf8');

console.log(`词条 ${n} 个，${(dictBin.length / 1024 / 1024).toFixed(2)} MB`);
console.log(`书 ${books.length} 本，目录 ${(booksBin.length / 1024).toFixed(0)} KB`);
for (const b of books) console.log(`  ${b.tag.padEnd(6)} ${b.name.padEnd(10)} ${String(b.words.length).padStart(5)} 词`);
