// 读音存档：一种音色的所有 .opus 收成一个 zip，仓库里只有这一个文件，不用存两万个散文件
//   data/audio/af_heart.zip  ← 英语（美音）14522 条，约 18.6MB
//   data/audio/vv11.zip      ← 日语 VOICEVOX，7996 条，约 7.5MB
// 用 zip 不用自定义格式：标准容器，资源管理器能直接打开看，坏了一条单独重合成再塞回去也方便。
// 这里手写读 zip（Node 只有 zlib，没有内置 zip），只用 deflate / store 两种方式，不支持 zip64（文件 < 4GB 都够）
// 用法：node tools/audiozip.js list af_heart        看看条目数、大小
//       node tools/audiozip.js extract af_heart     解到 data/audio/af_heart/（tts.py 增量合成、listen 试听用）
//       node tools/audiozip.js pack af_heart        目录 → zip（重新合成过几个词之后跑这个）
//
// 谁在用：audiopack.js 直接从 zip 里取（不落盘）、listen.js 用到时自动解一遍
const fs = require('fs');
const path = require('path');
const zlib = require('zlib');

const root = path.resolve(__dirname, '..');
const AUDIO = path.join(root, 'data', 'audio');
const zipPath = voice => path.join(AUDIO, voice + '.zip');
const dirPath = voice => path.join(AUDIO, voice);

/** 读整个 zip 到内存：Map(文件名 → Buffer)。跳过后缀是 / 的目录条目 */
function readZip(file) {
  const buf = fs.readFileSync(file);
  let e = buf.length - 22;                                   // 从末尾往前找 EOCD 'PK\x05\x06'
  while (e >= 0 && buf.readUInt32LE(e) !== 0x06054b50) e--;
  if (e < 0) throw new Error('不是 zip（找不到中央目录结尾）：' + file);
  const n = buf.readUInt16LE(e + 10), cd = buf.readUInt32LE(e + 16);
  if (n === 0xffff || cd === 0xffffffff) throw new Error('不支持 zip64：' + file);
  const out = new Map();
  let p = cd;
  for (let i = 0; i < n; i++) {
    if (buf.readUInt32LE(p) !== 0x02014b50) throw new Error('zip 中央目录坏了：' + file);
    const method = buf.readUInt16LE(p + 10);
    const csize = buf.readUInt32LE(p + 20), usize = buf.readUInt32LE(p + 24);
    const nl = buf.readUInt16LE(p + 28), el = buf.readUInt16LE(p + 30), cl = buf.readUInt16LE(p + 32);
    const lho = buf.readUInt32LE(p + 42);
    const name = buf.toString('utf8', p + 46, p + 46 + nl);
    p += 46 + nl + el + cl;
    if (name.endsWith('/')) continue;                        // 目录
    const start = lho + 30 + buf.readUInt16LE(lho + 26) + buf.readUInt16LE(lho + 28);   // 本地头的名字 / 扩展字段长度
    const raw = buf.subarray(start, start + csize);
    const data = method === 0 ? Buffer.from(raw)
      : method === 8 ? zlib.inflateRawSync(raw)
        : (() => { throw new Error(`zip 压缩方式 ${method} 不支持（只认 store / deflate）：` + name); })();
    if (data.length !== usize) throw new Error(`解压长度不对：${name}（${data.length} ≠ ${usize}）`);
    out.set(path.basename(name), data);
  }
  return out;
}

const CRC_T = Array.from({ length: 256 }, (_, i) => { let r = i; for (let k = 0; k < 8; k++) r = r & 1 ? 0xedb88320 ^ (r >>> 1) : r >>> 1; return r >>> 0; });
const crc32 = b => {
  if (zlib.crc32) return zlib.crc32(b) >>> 0;
  let c = 0xffffffff;
  for (const x of b) c = CRC_T[(c ^ x) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
};

/** 写 zip：只在 store 模式下写（Opus 已经压过了，deflate 没意义还慢），名字按 UTF-8 标 */
function writeZip(file, files) {
  const d = new Date();
  const time = (d.getHours() << 11) | (d.getMinutes() << 5) | (d.getSeconds() >> 1);
  const date = ((d.getFullYear() - 1980) << 9) | ((d.getMonth() + 1) << 5) | d.getDate();
  const locals = [], centrals = [];
  let off = 0;
  for (const [name, data] of files) {
    const n = Buffer.from(name, 'utf8');
    const crc = crc32(data);
    const lh = Buffer.alloc(30);
    lh.writeUInt32LE(0x04034b50, 0); lh.writeUInt16LE(20, 4); lh.writeUInt16LE(0x0800, 6);      // 0x0800 = 文件名 UTF-8
    lh.writeUInt16LE(0, 8); lh.writeUInt16LE(time, 10); lh.writeUInt16LE(date, 12);
    lh.writeUInt32LE(crc, 14); lh.writeUInt32LE(data.length, 18); lh.writeUInt32LE(data.length, 22);
    lh.writeUInt16LE(n.length, 26); lh.writeUInt16LE(0, 28);
    locals.push(lh, n, data);
    const ch = Buffer.alloc(46);
    ch.writeUInt32LE(0x02014b50, 0); ch.writeUInt16LE(20, 4); ch.writeUInt16LE(20, 6);
    ch.writeUInt16LE(0x0800, 8); ch.writeUInt16LE(0, 10); ch.writeUInt16LE(time, 12); ch.writeUInt16LE(date, 14);
    ch.writeUInt32LE(crc, 16); ch.writeUInt32LE(data.length, 20); ch.writeUInt32LE(data.length, 24);
    ch.writeUInt16LE(n.length, 28); ch.writeUInt16LE(0, 30); ch.writeUInt16LE(0, 32); ch.writeUInt16LE(0, 34);
    ch.writeUInt16LE(0, 36); ch.writeUInt32LE(0, 38); ch.writeUInt32LE(off, 42);
    centrals.push(ch, n);
    off += 30 + n.length + data.length;
  }
  const cd = Buffer.concat(centrals);
  const eocd = Buffer.alloc(22);
  eocd.writeUInt32LE(0x06054b50, 0);
  eocd.writeUInt16LE(files.size, 8); eocd.writeUInt16LE(files.size, 10);
  eocd.writeUInt32LE(cd.length, 12); eocd.writeUInt32LE(off, 16);
  fs.writeFileSync(file, Buffer.concat([...locals, cd, eocd]));
}

/** 目录 → <音色>.zip（重新合成过几个词之后跑这个） */
function pack(voice, dir = dirPath(voice)) {
  const names = fs.existsSync(dir) ? fs.readdirSync(dir).filter(f => f.endsWith('.opus')).sort() : [];
  if (!names.length) throw new Error('目录里没有 .opus：' + dir);
  const files = new Map(names.map(n => [n, fs.readFileSync(path.join(dir, n))]));
  writeZip(zipPath(voice), files);
  cache.delete(voice);
  console.log(`${voice}：${names.length} 个 .opus → ${path.relative(root, zipPath(voice))}（${(fs.statSync(zipPath(voice)).size / 1048576).toFixed(1)}MB）`);
  return files.size;
}

const cache = new Map();
/** 按音色拿到 Map(key.opus → 字节)；没 zip 返回 null（调用方回落到目录） */
function load(voice) {
  if (!cache.has(voice)) {
    const f = zipPath(voice);
    cache.set(voice, fs.existsSync(f) ? readZip(f) : null);
  }
  return cache.get(voice);
}

/** 取某条读音的 .opus 字节：先 zip，再目录；都没有返回 null */
function opus(voice, key) {
  const m = load(voice);
  if (m) return m.get(key + '.opus') || null;
  const f = path.join(dirPath(voice), key + '.opus');
  return fs.existsSync(f) ? fs.readFileSync(f) : null;
}

function extract(voice, dir = dirPath(voice)) {
  const m = load(voice);
  if (!m) throw new Error('没有 ' + path.relative(root, zipPath(voice)));
  fs.mkdirSync(dir, { recursive: true });
  let n = 0;
  for (const [name, data] of m) {
    fs.writeFileSync(path.join(dir, name), data);
    n++;
  }
  console.log(`${voice}：解出 ${n} 个 .opus → ${path.relative(root, dir)}`);
  return n;
}

/** 目录不在（或者是空的）、但 zip 在，就解一遍（listen.js 用；tts.py 增量合成也认目录） */
function ensureDir(voice) {
  const d = dirPath(voice);
  const ready = fs.existsSync(d) && fs.readdirSync(d).some(f => f.endsWith('.opus'));
  if (ready) return d;
  if (!load(voice)) return null;
  console.log(`没有 ${path.relative(root, d)}，先从 ${voice}.zip 解出来（只有试听 / 重合成用得到）`);
  extract(voice);
  return d;
}

function list(voice) {
  const m = load(voice);
  if (!m) { console.log('没有 ' + path.relative(root, zipPath(voice))); return 1; }
  let bad = 0, min = Infinity, max = 0, sum = 0;
  for (const [name, b] of m) {
    if (b.toString('latin1', 0, 4) !== 'OggS') bad++;
    else { min = Math.min(min, b.length); max = Math.max(max, b.length); sum += b.length; }
  }
  console.log(`${voice}.zip：${m.size} 条，${(fs.statSync(zipPath(voice)).size / 1048576).toFixed(1)}MB；`
    + `每条 ${(min / 1024).toFixed(1)}～${(max / 1024).toFixed(1)}KB（平均 ${(sum / m.size / 1024).toFixed(1)}KB）；坏条目 ${bad}`);
  return bad ? 1 : 0;
}

if (require.main === module) {
  const [cmd, voice] = process.argv.slice(2);
  if (!cmd || !voice || !['list', 'extract', 'pack'].includes(cmd)) {
    console.log('用法：node tools/audiozip.js list|extract|pack <音色>');
    process.exit(1);
  }
  ({ list: () => list(voice), extract: () => extract(voice), pack: () => pack(voice) })[cmd]();
}

module.exports = { readZip, writeZip, crc32, load, opus, pack, extract, ensureDir, list, zipPath, dirPath };
