// 读音打包：一本书 + 一种音色 → 一个二进制文件，直接放进 Flash
// 用法：node tools/audiopack.js cet4 af_heart        （先用 tools/tts.py 合成）
//       node tools/audiopack.js n5 vv11                  日语用 VOICEVOX 玄野武宏（11）合成的读音
//       node tools/audiopack.js cet4 af_heart --check  打完包再解出几个词，和原文件逐字节比对解码结果
// 输入：data/audio/<音色>.zip 里的 <键>.opus（tts.py 的输出，Ogg Opus，16kHz 单声道 12kbps 60ms 帧）；
//       没有 zip 时回落到 data/audio/<音色>/ 目录（tools/audiozip.js extract 出来的那份）
// 输出：data/audio/pack/<书>_<音色>.bin
//
// 格式（小端）：
//   文件头 20 字节：'WCAU' | 版本 u8 = 1 | 语言 u8（0 美式英语、1 英式英语、2 日语）| 帧长 ms u8 = 60 | 保留 u8
//                   | 采样率 u16 = 16000 | 解码后开头丢掉的采样数 u16（Opus 编码器延迟，16kHz 下的采样数）
//                   | 词数 u32 | 这本书词号表的 CRC32 u32（词库重新生成后对不上，就知道包过期了）
//   索引：(词数 + 1) 个 u32，第 i 个词的数据在 [off[i], off[i+1])，相对数据区开头；长度为 0 = 这个词没有读音
//   数据区：每个词是一串 Opus 包，每包前面 1 字节长度（12kbps 60ms 帧最大约 112 字节，放得下）
//   第 i 个词 = books.json 里这本书 words 的第 i 个，机器上按"书里的序号"直接查
const fs = require('fs');
const path = require('path');
const crypto = require('crypto');
const { execFileSync } = require('child_process');
const { opus } = require('./audiozip');

const root = path.resolve(__dirname, '..');
const FFMPEG = 'C:/Users/LucianXu/ffmpeg/ffmpeg-8.0.1-essentials_build/ffmpeg-8.0.1-essentials_build/bin/ffmpeg.exe';
const [tag, voice = 'af_heart', ...flags] = process.argv.slice(2);
if (!tag) { console.log('用法：node tools/audiopack.js <书 tag> <音色> [--check]'); process.exit(1); }
const LANG = { a: ['en-us', 0], b: ['en-gb', 1], j: ['ja', 2], v: ['ja', 2], n: ['ja', 2] }[voice[0]];   // vvN/vv11 = VOICEVOX 日语；nanami = edge 日语

// ---------- 找书、算键（和 tts.py 一样）----------
let group, dict, book;
for (const [d, g] of [['books', 'en'], ['books_ja', 'ja']]) {
  const bs = JSON.parse(fs.readFileSync(path.join(root, 'data', d, 'books.json'), 'utf8'));
  const b = bs.find(x => x.tag === tag);
  if (b) { group = g; book = b; dict = JSON.parse(fs.readFileSync(path.join(root, 'data', d, 'dict.json'), 'utf8')); break; }
}
if (!book) throw new Error('没有这本书：' + tag);
// 日语 Kokoro 按读音算键（同音词共用）；VOICEVOX（vvN）按"写法|读音"算键（同音词分开，声调不同）
const readingOf = e => (e.r || '').split('・')[0];
const textOf = e => (group === 'en' ? e.w : voice.startsWith('vv') ? e.w + (readingOf(e) ? '|' + readingOf(e) : '') : (readingOf(e) || e.w));
const keyOf = t => crypto.createHash('sha1').update(LANG[0] + '|' + t, 'utf8').digest('hex').slice(0, 16);

// ---------- Ogg ----------
const CRC_T = Array.from({ length: 256 }, (_, i) => { let r = i << 24; for (let k = 0; k < 8; k++) r = r & 0x80000000 ? (r << 1) ^ 0x04c11db7 : r << 1; return r >>> 0; });
const oggCrc = b => { let c = 0; for (const x of b) c = ((c << 8) ^ CRC_T[((c >>> 24) ^ x) & 0xff]) >>> 0; return c; };
function oggRead(buf) {   // → { head: OpusHead 包, pkts: 音频包 }
  const pkts = []; let cur = [], p = 0;
  while (p < buf.length) {
    if (buf.toString('latin1', p, p + 4) !== 'OggS') throw new Error('不是 Ogg 页');
    const nseg = buf[p + 26]; let q = p + 27 + nseg;
    for (const l of buf.subarray(p + 27, p + 27 + nseg)) { cur.push(buf.subarray(q, q + l)); q += l; if (l < 255) { pkts.push(Buffer.concat(cur)); cur = []; } }
    p = q;
  }
  return { head: pkts[0], pkts: pkts.slice(2) };
}
// RFC 6716 TOC 字节 → 单个 Opus 包在 48kHz 下的采样数（支持 2.5～60ms 单帧或多帧包）
function opusPacketSamples48k(pkt) {
  if (!pkt || !pkt.length) return 0;
  const toc = pkt[0], cfg = toc >> 3, code = toc & 3;
  let frame;
  if (cfg < 12) frame = [480, 960, 1920, 2880][cfg & 3];
  else if (cfg < 16) frame = [480, 960][cfg & 1];
  else frame = [120, 240, 480, 960][cfg & 3];
  const nframes = code === 0 ? 1 : (code === 1 || code === 2) ? 2 : (pkt.length > 1 ? (pkt[1] & 0x3f) : 1);
  return frame * nframes;
}
function oggWrite(head, pkts) {   // 校验用：把裸包重新封成 Ogg Opus，一包一页
  const pages = []; let seq = 0, gran = 0n;
  const page = (data, type, g) => {
    const lace = []; for (let n = data.length; ; n -= 255) { lace.push(Math.min(n, 255)); if (n < 255) break; }
    const h = Buffer.alloc(27 + lace.length);
    h.write('OggS', 0, 'latin1'); h[5] = type; h.writeBigInt64LE(g, 6); h.writeUInt32LE(0x57434155, 14); h.writeUInt32LE(seq++, 18);
    h[26] = lace.length; Buffer.from(lace).copy(h, 27);
    const pg = Buffer.concat([h, data]); pg.writeUInt32LE(oggCrc(pg), 22); pages.push(pg);
  };
  const tags = Buffer.concat([Buffer.from('OpusTags', 'latin1'), Buffer.from([4, 0, 0, 0]), Buffer.from('wcau', 'latin1'), Buffer.alloc(4)]);
  page(head, 2, 0n); page(tags, 0, 0n);
  pkts.forEach((p, i) => { gran += BigInt(opusPacketSamples48k(p)); page(p, i === pkts.length - 1 ? 4 : 0, gran + BigInt(head.readUInt16LE(10))); });
  return Buffer.concat(pages);
}

// ---------- 打包 ----------
const words = book.words.map(i => dict[i]);
const blobs = [], missing = [];
let preSkip = null, frameMs = 60, maxPkt = 0, maxBlob = 0;
for (const e of words) {
  const data = opus(voice, keyOf(textOf(e)));
  if (!data) { blobs.push(Buffer.alloc(0)); missing.push(e.w); continue; }
  const { head, pkts } = oggRead(data);
  const ps = Math.round(head.readUInt16LE(10) / 3);   // OpusHead 里的 pre-skip 是 48kHz 采样数，换成 16kHz
  if (preSkip === null) {
    preSkip = ps;
    if (pkts.length) frameMs = Math.round(opusPacketSamples48k(pkts[0]) / 48);
  } else if (ps !== preSkip) throw new Error('pre-skip 不一致：' + e.w);
  for (const p of pkts) { if (p.length > 255) throw new Error('包超过 255 字节：' + e.w); maxPkt = Math.max(maxPkt, p.length); }
  const blob = Buffer.concat(pkts.flatMap(p => [Buffer.from([p.length]), p]));
  maxBlob = Math.max(maxBlob, blob.length);
  blobs.push(blob);
}
const n = words.length;
const ids = Buffer.alloc(n * 2); book.words.forEach((id, i) => ids.writeUInt16LE(id, i * 2));
const head = Buffer.alloc(20);
head.write('WCAU', 0, 'latin1'); head[4] = 1; head[5] = LANG[1]; head[6] = frameMs;
head.writeUInt16LE(16000, 8); head.writeUInt16LE(preSkip || 0, 10); head.writeUInt32LE(n, 12);
head.writeUInt32LE(require('zlib').crc32 ? require('zlib').crc32(ids) : oggCrc(ids), 16);
const index = Buffer.alloc((n + 1) * 4);
let off = 0; blobs.forEach((b, i) => { index.writeUInt32LE(off, i * 4); off += b.length; }); index.writeUInt32LE(off, n * 4);
const out = path.join(root, 'data', 'audio', 'pack');
fs.mkdirSync(out, { recursive: true });
const file = path.join(out, `${tag}_${voice}.bin`);
const all = Buffer.concat([head, index, ...blobs]);
fs.writeFileSync(file, all);
const have = n - missing.length;
const kb = x => (x / 1024).toFixed(0) + 'KB';
console.log(`${book.name} ${voice}：${n} 词，有读音 ${have}，缺 ${missing.length}；文件 ${kb(all.length)}（索引 ${kb(index.length)}，数据 ${kb(off)}），帧长 ${frameMs}ms，最大包 ${maxPkt}B，最大词 ${maxBlob}B`);
if (have) console.log(`  平均每词 ${(off / have).toFixed(0)}B；整本合成完估计 ${(((off / have) * n + index.length + 20) / 1048576).toFixed(2)}MB`);
console.log('  输出 ' + path.relative(root, file));

// ---------- 校验：从包里取几个词，重新封 Ogg，解码后和原文件的解码结果逐字节比 ----------
if (flags.includes('--check')) {
  // 按 48kHz 比（ffmpeg 的 Opus 解码器固定出 48kHz）：再重采样到 16kHz 的话，两个文件总长不同，重采样器结尾冲刷会让最后几个采样略有差别
  const decode = f => execFileSync(FFMPEG, ['-loglevel', 'error', '-i', f, '-f', 's16le', '-ac', '1', '-ar', '48000', 'pipe:1'], { maxBuffer: 1 << 26 });
  const tmp = path.join(require('os').tmpdir(), 'wcau_check.opus');
  const tmpSrc = path.join(require('os').tmpdir(), 'wcau_src.opus');
  let ok = 0, bad = 0, maxTail = 0;
  words.forEach((e, i) => {
    if (i >= 8 || !blobs[i].length) return;
    const src = opus(voice, keyOf(textOf(e)));
    const s = all.readUInt32LE(20 + i * 4), t = all.readUInt32LE(20 + (i + 1) * 4), base = 20 + index.length;
    const blob = all.subarray(base + s, base + t), pkts = [];
    for (let q = 0; q < blob.length;) { pkts.push(blob.subarray(q + 1, q + 1 + blob[q])); q += 1 + blob[q]; }
    fs.writeFileSync(tmpSrc, src);
    fs.writeFileSync(tmp, oggWrite(oggRead(src).head, pkts));
    // 原文件 Ogg 最后一页记了实际采样数，解码时裁掉最后一帧的填充；裸包没有这个信息，会多出不到一帧的静音
    const a = decode(tmpSrc), b = decode(tmp), tail = (b.length - a.length) / 2;
    const maxPad = pkts.length ? opusPacketSamples48k(pkts[pkts.length - 1]) : 2880;
    if (b.subarray(0, a.length).equals(a) && tail >= 0 && tail < maxPad) { ok++; maxTail = Math.max(maxTail, tail); }
    else { bad++; console.log(`  ${e.w}：解码结果不一样（${a.length} / ${b.length} 字节）`); }
  });
  console.log(`  校验：${ok} 个词从包里解出来和原文件一样（末尾最多多出 ${(maxTail / 48).toFixed(0)}ms 填充）${bad ? `，${bad} 个不一样` : ''}`);
}
