// 生成仅供本机烧录的 CET4 例句包，保持现有词号和音频索引顺序。
const fs = require('fs');
const path = require('path');
const root = path.resolve(__dirname, '..');
const read = file => fs.readFileSync(path.join(root, file));
const db = read('data/db/cet4.bin');
const book = JSON.parse(read('data/books/books.json')).find(b => b.tag === 'cet4');
const dict = JSON.parse(read('data/books/dict.json'));
const n = book.words.length;
const base = 20 + 4 * (n + 1);
if (db.toString('ascii', 0, 4) !== 'WCDB' || db.readUInt32LE(8) !== n) throw Error('CET4 词库不匹配');
const clean = s => (s || '').replace(/\s+/gu, ' ').trim();
const head = Buffer.alloc(base);
head.write('WCEX');
head[4] = 1;
head.writeUInt32LE(n, 8);
head.writeUInt32LE(db.readUInt32LE(12), 12);
const chars = new Set('例句释义译文无例句设置自动读音开关返回上键下键切换菜单未安装包');
const entries = [];
let size = 0, covered = 0;
for (const [i, id] of book.words.entries()) {
  const e = dict[id];
  const p = base + db.readUInt32LE(20 + i * 4);
  if (db.toString('utf8', p + 1, p + 1 + db[p]) !== e.w) throw Error(`词号不匹配：${i}`);
  const examples = (e.s || []).filter(s => clean(s.ex?.[0]) && clean(s.ex?.[1])).slice(0, 3);
  const lines = examples.map(s => [clean(s.cn || e.cn), clean(s.ex[0]), clean(s.ex[1])]
    .map((text, j) => `${['释义: ', '例句: ', '译文: '][j]}${text}`).join('\n'));
  const text = lines.join('\n\n');
  for (const ch of text) if (ch >= ' ' && ch.codePointAt(0) <= 0xffff) chars.add(ch);
  const entry = Buffer.from(text);
  if (entry.length >= 2048) throw Error(`例句条目超过固件缓冲：${i}`);
  if (entry.length) covered++;
  head.writeUInt32LE(size, 20 + i * 4);
  entries.push(entry);
  size += entry.length;
}
head.writeUInt32LE(size, 20 + n * 4);
if (base + size > 0x180000) throw Error('例句包放不进分区');
const out = path.join(root, 'firmware', 'mvp', '.pio', 'local');
fs.mkdirSync(out, { recursive: true });
fs.writeFileSync(path.join(out, 'cet4.examples.bin'), Buffer.concat([head, ...entries]));
fs.writeFileSync(path.join(out, 'examples.chars.txt'), [...chars].sort().join(''));
console.log(`${covered}/${n} 个词有例句，例句包 ${base + size} 字节（仅本地）`);
