// 把一本书的词条打成设备用的二进制（MVP 版，不压缩，直接查）
//
//   node tools/dbpack.js cet4            → data/db/cet4.bin
//   node tools/dbpack.js cet4 --chars    → 顺带打印需要的字符集大小
//
// 格式（小端）：
//   0  'WCDB'
//   4  u8  版本 = 1
//   5  u8  语言（0 英语、1 日语）
//   6  u16 保留
//   8  u32 词数
//   12 u32 词表 CRC32（pack 文件头里也有一份，对不上说明词库变了）
//   16 u32 索引偏移（= 20）
//   20 索引：(n+1) 个 u32，相对数据区起点
//   数据区：每条 = [u8 词长][词][u8 音标长][音标][u8 释义长][释义]
//   释义 = 前两条 cn 用 \n 连起来（设备上最多显示 4 行 12px）
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');

const root = path.resolve(__dirname, '..');
const [tag = 'cet4', ...flags] = process.argv.slice(2);

const booksFile = path.join(root, 'data', 'books', 'books.json');
const books = JSON.parse(fs.readFileSync(booksFile, 'utf8'));
const book = books.find(b => b.tag === tag);
if (!book) throw new Error('没有这本书: ' + tag);
const dict = JSON.parse(fs.readFileSync(path.join(root, 'data', 'books', 'dict.json'), 'utf8'));

const entries = [];
for (const wi of book.words) {
    const e = dict[wi];
    if (!e) continue;
    const w = e.w || '';
    const ph = e.ph || '';
    let cn = (e.cn && e.cn.length) ? e.cn.slice(0, 2).join('\n') : '';
    if (Buffer.byteLength(w) > 200 || Buffer.byteLength(ph) > 200 || Buffer.byteLength(cn) > 250) {
        cn = Buffer.from(cn, 'utf8').subarray(0, 240).toString('utf8').replace(/\uFFFD+$/, '');
    }
    entries.push({ w, ph, cn });
}

// CRC32 用词表本身算，和 audiopack 的约定一致
const crcTable = (() => {
    const t = new Uint32Array(256);
    for (let i = 0; i < 256; i++) {
        let c = i;
        for (let k = 0; k < 8; k++) c = (c & 1) ? (0xEDB88320 ^ (c >>> 1)) : (c >>> 1);
        t[i] = c >>> 0;
    }
    return t;
})();
function crc32(buf) {
    let c = 0xFFFFFFFF;
    for (const b of buf) c = crcTable[(c ^ b) & 0xFF] ^ (c >>> 8);
    return (c ^ 0xFFFFFFFF) >>> 0;
}

// 词表 = 每条的 "词\0" 拼起来，给 pack 对账用（和取词顺序一致）
const wordList = Buffer.from(entries.map(e => e.w + '\0').join(''), 'utf8');
const crc = crc32(wordList);

const blobs = entries.map(e => {
    const w = Buffer.from(e.w, 'utf8');
    const p = Buffer.from(e.ph, 'utf8');
    const c = Buffer.from(e.cn, 'utf8');
    return Buffer.concat([Buffer.from([w.length]), w, Buffer.from([p.length]), p, Buffer.from([c.length]), c]);
});

const n = blobs.length;
const index = Buffer.alloc(4 * (n + 1));
let off = 0;
for (let i = 0; i < n; i++) { index.writeUInt32LE(off, 4 * i); off += blobs[i].length; }
index.writeUInt32LE(off, 4 * n);

const head = Buffer.alloc(20);
head.write('WCDB', 0, 'ascii');
head[4] = 1;                       // 版本
head[5] = 0;                       // 英语
head.writeUInt16LE(0, 6);
head.writeUInt32LE(n, 8);
head.writeUInt32LE(crc, 12);
head.writeUInt32LE(20, 16);

const out = Buffer.concat([head, index, ...blobs]);
const dir = path.join(root, 'data', 'db');
fs.mkdirSync(dir, { recursive: true });
const file = path.join(dir, tag + '.bin');
fs.writeFileSync(file, out);

const chars = new Set();
for (const e of entries) for (const ch of (e.w + e.ph + e.cn)) chars.add(ch);
console.log(`${tag}: ${n} 词, ${(out.length / 1024).toFixed(0)} KB, CRC %08x → ${path.relative(root, file)}`, crc);
if (flags.includes('--chars')) console.log('字符集', chars.size, '个:', [...chars].slice(0, 40).join(''));
fs.writeFileSync(path.join(dir, tag + '.chars.txt'), [...chars].join(''), 'utf8');
