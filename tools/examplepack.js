// 生成英日词书共用的例句包。先运行 node tools/dictpack.js。
// WCEX v2（小端）：24 字节头 | 每词 6 字节索引 | (块数+1) 个 u32 偏移 | zlib 块。
// 词索引为 u16 块号、u16 解压后偏移、u16 长度（0 表示无例句）。
// 块偏移相对于包头。每块最多 16 条、解压后最多 8192 字节。
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');
const root = path.resolve(__dirname, '..');
const out = path.join(root, 'firmware', 'mvp', '.pio', 'local');
const dict = fs.readFileSync(path.join(out, 'dict.bin'));
const entries = ['books', 'books_ja', 'books_phrase'].flatMap(dir =>
    JSON.parse(fs.readFileSync(path.join(root, 'data', dir, 'dict.json'), 'utf8'))
        .map(entry => ({entry, english: dir !== 'books_ja'})));
const n = entries.length;
if (dict.toString('ascii', 0, 4) !== 'WCDT' || dict.readUInt32LE(8) !== n) {
    throw new Error('全局词库不匹配，请先运行 node tools/dictpack.js');
}
const dictBase = 20 + 4 * (n + 1);
const clean = s => (typeof s === 'string' ? s : '').replace(/\s+/gu, ' ').trim();
const wordIndex = Buffer.alloc(n * 6);
const chunks = [];
const originals = [];
const chars = new Set();
let pending = [], size = 0, count = 0, pairs = 0;
function flush() {
    if (!pending.length) return;
    const raw = Buffer.concat(pending, size);
    const packed = zlib.deflateSync(raw, {level: 9});
    if (packed.length > 8192 + 64) throw new Error('压缩块超出固件读缓冲');
    chunks.push(packed);
    pending = [];
    size = 0;
}
for (const [i, {entry: e, english}] of entries.entries()) {
    const p = dictBase + dict.readUInt32LE(20 + i * 4);
    if (dict.toString('utf8', p + 1, p + 1 + dict[p]) !== (e.w || '')) throw new Error(`全局词号不匹配：${i}`);
    const senses = Array.isArray(e.s) ? e.s : [];
    const text = senses.map(s => {
        const en = english ? clean(s.en) : '';
        const [original, translation] = Array.isArray(s.ex) ? s.ex.map(clean) : [];
        if (original && translation) pairs++;
        // 单换行分隔例句原文和译文，空行分隔释义、例句和义项。
        const example = [original, translation].filter(Boolean).join('\n');
        return [en, example].filter(Boolean).join('\n\n');
    }).filter(Boolean).join('\n\n');
    const row = Buffer.from(text);
    originals.push(row);
    if (!row.length) continue;
    if (row.length >= 2048) throw new Error(`例句条目超过固件缓冲：${i}`);
    if (pending.length === 16 || size + row.length > 8192) flush();
    wordIndex.writeUInt16LE(chunks.length, i * 6);
    wordIndex.writeUInt16LE(size, i * 6 + 2);
    wordIndex.writeUInt16LE(row.length, i * 6 + 4);
    pending.push(row);
    size += row.length;
    count++;
    for (const ch of text) if (ch > ' ' && ch.codePointAt(0) <= 0xffff) chars.add(ch);
}
flush();
const head = Buffer.alloc(24);
head.write('WCEX');
head.writeUInt32LE(2, 4);
head.writeUInt32LE(n, 8);
head.writeUInt32LE(dict.readUInt32LE(12), 12);
head.writeUInt32LE(chunks.length, 16);
const blockIndex = Buffer.alloc(4 * (chunks.length + 1));
let end = head.length + wordIndex.length + blockIndex.length;
chunks.forEach((chunk, i) => {
    blockIndex.writeUInt32LE(end, i * 4);
    end += chunk.length;
});
blockIndex.writeUInt32LE(end, chunks.length * 4);
head.writeUInt32LE(end, 20);
const EX_PART = 0x3E0000;   // 3.875 MiB（和 partitions.csv 的 examples 一致）
if (end > EX_PART) throw new Error(`详解包放不进 3.875 MiB 分区：${end} 字节`);
const image = Buffer.concat([head, wordIndex, blockIndex, ...chunks], end);
// 用最终镜像的索引逐词回读，防止索引错位、截断或压缩不可逆。
const blockBase = head.length + wordIndex.length;
let lastBlock = -1, decoded;
for (const [i, expected] of originals.entries()) {
    const pos = head.length + i * 6;
    const len = image.readUInt16LE(pos + 4);
    if (len !== expected.length) throw new Error(`例句长度校验失败：${i}`);
    if (!len) continue;
    const block = image.readUInt16LE(pos);
    if (block !== lastBlock) {
        const start = image.readUInt32LE(blockBase + block * 4);
        const stop = image.readUInt32LE(blockBase + (block + 1) * 4);
        decoded = zlib.inflateSync(image.subarray(start, stop), {maxOutputLength: 8192});
        lastBlock = block;
    }
    const off = image.readUInt16LE(pos + 2);
    if (!decoded.subarray(off, off + len).equals(expected)) throw new Error(`例句回读校验失败：${i}`);
}
fs.writeFileSync(path.join(out, 'examples.bin'), image);
fs.writeFileSync(path.join(out, 'examples.chars.txt'), [...chars].sort().join(''));
console.log(`${count}/${n} 个词有例句，共 ${pairs} 组；${chunks.length} 块，${end} 字节（已逐词回读校验）`);
