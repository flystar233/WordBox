// 用 OK JLPT N5–N1 生成设备用日语词书。--dry 只检查，不写入。
const fs = require('node:fs');
const path = require('node:path');
const { createHash } = require('node:crypto');

const data = path.resolve(__dirname, '..', 'data');
const src = path.join(data, 'src', 'jlpt', 'okjlpt');
const out = path.join(data, 'books_ja');
const levels = [[5, 805], [4, 754], [3, 1463], [2, 2045], [1, 939]];
// 现有 Nanami 读音包按 N5 书内顺序索引，不能只检查词数。
const n5AudioOrder = '78c892fdb849736520ce7aa2af943b39cf6d4a9a2b848d7b56940d6ebcd01d1c';
const kanaKey = e => (e.r || e.w).replace(/[ァ-ヶ]/g, c => String.fromCharCode(c.charCodeAt(0) - 0x60));
const jaSort = (a, b) => kanaKey(a.e).localeCompare(kanaKey(b.e), 'ja') || a.e.w.localeCompare(b.e.w, 'ja');
const seen = new Set();
const all = [];
const books = levels.map(([lv, count], book) => {
    const tag = `n${lv}`;
    const rows = JSON.parse(fs.readFileSync(path.join(src, `${tag}.json`), 'utf8'));
    if (rows.length !== count) throw new Error(`${tag}：需要 ${count} 词，实际 ${rows.length} 词`);
    let pairs = 0;
    for (const row of rows) {
        const { id, word, reading, meaning } = row;
        if (!id || seen.has(id)) throw new Error(`${tag}：空白或重复 ID：${id}`);
        seen.add(id);
        for (const field of [word, reading, meaning]) {
            if (typeof field !== 'string' || !field.trim() || Buffer.byteLength(field) > 255) {
                throw new Error(`${tag} ${word} (${id})：词条字段为空或超出 255 字节`);
            }
        }
        const sense = { cn: meaning.trim() };
        if (row.pos) sense.p = row.pos;
        if (row.example && row.exampleCn) {
            sense.ex = [row.example, row.exampleCn];
            pairs++;
        }
        const e = { w: word, lv, bk: [book], s: [sense], oid: id };
        if (reading.trim() !== word) e.r = reading.trim();
        all.push({ e, book });
    }
    console.log(`${tag.toUpperCase()}：${count} 词，${pairs} 组双语例句`);
    return { id: book, tag, name: tag.toUpperCase(), count, words: [] };
});
all.sort(jaSort);
const dict = all.map(({ e, book }, i) => {
    books[book].words.push(i);
    return e;
});
const order = books[0].words.map(i => dict[i].oid).join('\n');
if (createHash('sha256').update(order).digest('hex') !== n5AudioOrder) {
    throw new Error('N5 顺序与现有 Nanami 读音包不匹配');
}
console.log(`总计 ${dict.length} 词，N5 词序与 Nanami 一致`);
if (!process.argv.includes('--dry')) {
    fs.mkdirSync(out, { recursive: true });
    const write = (name, rows) => fs.writeFileSync(path.join(out, `${name}.json`), '[\n' + rows.map(e => JSON.stringify(e)).join(',\n') + '\n]\n');
    write('dict', dict);
    write('books', books);
}
