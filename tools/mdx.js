// MDict .mdx 读取（引擎 1.x / 2.0；关键词索引加密 Encrypted=2；块压缩 none / zlib，LZO 用到再加）
// 用法：const { readMdx } = require('./mdx'); const { header, entries } = readMdx(file)  // entries: [[key, html], ...]
const fs = require('fs');
const zlib = require('zlib');

// ---------- RIPEMD-128 ----------
const R = [
  0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15,
  7, 4, 13, 1, 10, 6, 15, 3, 12, 0, 9, 5, 2, 14, 11, 8,
  3, 10, 14, 4, 9, 15, 8, 1, 2, 7, 0, 6, 13, 11, 5, 12,
  1, 9, 11, 10, 0, 8, 12, 4, 13, 3, 7, 15, 14, 5, 6, 2];
const RP = [
  5, 14, 7, 0, 9, 2, 11, 4, 13, 6, 15, 8, 1, 10, 3, 12,
  6, 11, 3, 7, 0, 13, 5, 10, 14, 15, 8, 12, 4, 9, 1, 2,
  15, 5, 1, 3, 7, 14, 6, 9, 11, 8, 12, 2, 10, 0, 4, 13,
  8, 6, 4, 1, 3, 11, 15, 0, 5, 12, 2, 13, 9, 7, 10, 14];
const SL = [
  11, 14, 15, 12, 5, 8, 7, 9, 11, 13, 14, 15, 6, 7, 9, 8,
  7, 6, 8, 13, 11, 9, 7, 15, 7, 12, 15, 9, 11, 7, 13, 12,
  11, 13, 6, 7, 14, 9, 13, 15, 14, 8, 13, 6, 5, 12, 7, 5,
  11, 12, 14, 15, 14, 15, 9, 8, 9, 14, 5, 6, 8, 6, 5, 12];
const SR = [
  8, 9, 9, 11, 13, 15, 15, 5, 7, 7, 8, 11, 14, 14, 12, 6,
  9, 13, 15, 7, 12, 8, 9, 11, 7, 7, 12, 7, 6, 15, 13, 11,
  9, 7, 15, 11, 8, 6, 6, 14, 12, 13, 5, 14, 13, 13, 7, 5,
  15, 5, 8, 11, 14, 14, 6, 14, 6, 9, 12, 9, 12, 5, 15, 8];
const KL = [0, 0x5A827999, 0x6ED9EBA1, 0x8F1BBCDC];
const KR = [0x50A28BE6, 0x5C4DD124, 0x6D703EF3, 0];
const F = [
  (x, y, z) => x ^ y ^ z,
  (x, y, z) => (x & y) | (~x & z),
  (x, y, z) => (x | ~y) ^ z,
  (x, y, z) => (x & z) | (y & ~z)];
const rol = (x, n) => (x << n) | (x >>> (32 - n));

function ripemd128(msg) {
  const len = msg.length;
  const padLen = ((len + 8) >> 6 << 6) + 64;
  const m = Buffer.alloc(padLen);
  msg.copy(m);
  m[len] = 0x80;
  m.writeUInt32LE((len * 8) >>> 0, padLen - 8);
  m.writeUInt32LE(Math.floor(len / 0x20000000), padLen - 4);
  let h = [0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476];
  for (let o = 0; o < padLen; o += 64) {
    const X = [];
    for (let i = 0; i < 16; i++) X.push(m.readInt32LE(o + i * 4));
    let [a, b, c, d] = h, [ap, bp, cp, dp] = h;
    for (let j = 0; j < 64; j++) {
      const r = j >> 4;
      let t = rol((a + F[r](b, c, d) + X[R[j]] + KL[r]) | 0, SL[j]);
      a = d; d = c; c = b; b = t;
      t = rol((ap + F[3 - r](bp, cp, dp) + X[RP[j]] + KR[r]) | 0, SR[j]);
      ap = dp; dp = cp; cp = bp; bp = t;
    }
    const t = (h[1] + c + dp) | 0;
    h[1] = (h[2] + d + ap) | 0;
    h[2] = (h[3] + a + bp) | 0;
    h[3] = (h[0] + b + cp) | 0;
    h[0] = t;
  }
  const out = Buffer.alloc(16);
  h.forEach((v, i) => out.writeInt32LE(v, i * 4));
  return out;
}

// ---------- MDX ----------
function fastDecrypt(data, key) {
  const out = Buffer.alloc(data.length);
  let prev = 0x36;
  for (let i = 0; i < data.length; i++) {
    let t = ((data[i] >> 4) | (data[i] << 4)) & 0xff;
    t = t ^ prev ^ (i & 0xff) ^ key[i % key.length];
    prev = data[i];
    out[i] = t;
  }
  return out;
}

// LZO1X 解压（按 minilzo 的 lzo1x_decompress_safe 写），size 是解压后的大小
function lzo1x(src, size) {
  const out = Buffer.alloc(size);
  let ip = 0, op = 0, t, m;
  const need = n => { if (op + n > size) throw new Error('LZO 输出越界'); };
  const lit = n => { need(n); src.copy(out, op, ip, ip + n); op += n; ip += n; };
  const copyMatch = (pos, n) => {
    if (pos < 0) throw new Error('LZO 回看越界');
    need(n);
    for (let i = 0; i < n; i++) out[op++] = out[pos++];
  };
  const len = (base) => { let x = 0; while (src[ip] === 0) { x += 255; ip++; } return x + base + src[ip++]; };
  let state = 'start';
  for (;;) {
    if (state === 'start') {
      if (src[ip] > 17) {
        t = src[ip++] - 17;
        if (t < 4) { lit(t); t = src[ip++]; state = 'match'; continue; }
        lit(t); state = 'first'; continue;
      }
      state = 'loop';
    }
    if (state === 'loop') {
      t = src[ip++];
      if (t >= 16) { state = 'match'; continue; }
      if (t === 0) t = len(15);
      lit(t + 3);
      state = 'first';
    }
    if (state === 'first') {
      t = src[ip++];
      if (t >= 16) { state = 'match'; continue; }
      m = op - 0x801 - (t >> 2) - (src[ip++] << 2);
      copyMatch(m, 3);
      state = 'done';
    }
    if (state === 'match') {
      if (t >= 64) {
        m = op - 1 - ((t >> 2) & 7) - (src[ip++] << 3);
        copyMatch(m, (t >> 5) + 1);
      } else if (t >= 32) {
        t &= 31;
        if (t === 0) t = len(31);
        m = op - 1 - ((src[ip] >> 2) + (src[ip + 1] << 6)); ip += 2;
        copyMatch(m, t + 2);
      } else if (t >= 16) {
        m = op - ((t & 8) << 11);
        t &= 7;
        if (t === 0) t = len(7);
        m -= (src[ip] >> 2) + (src[ip + 1] << 6); ip += 2;
        if (m === op) break;   // 结束标记
        copyMatch(m - 0x4000, t + 2);
      } else {
        m = op - 1 - (t >> 2) - (src[ip++] << 2);
        copyMatch(m, 2);
      }
      state = 'done';
    }
    if (state === 'done') {
      t = src[ip - 2] & 3;
      if (t === 0) { state = 'loop'; continue; }
      lit(t);
      t = src[ip++];
      state = 'match';
    }
  }
  if (op !== size) throw new Error(`LZO 解压大小不对 ${op} / ${size}`);
  return out;
}

function decompressBlock(buf, size) {
  const type = buf.readUInt32LE(0);
  const body = buf.subarray(8);
  if (type === 0) return body;
  if (type === 2) return zlib.inflateSync(body);
  if (type === 1) return lzo1x(body, size);
  throw new Error('不支持的压缩类型 ' + type);
}

// 引擎 1.x 和 2.0 的区别：1.x 的数字都是 4 字节；关键词块信息不压缩，首末词长度 1 字节、不带结尾的 0；
// 关键词区头部没有校验和和"解压后大小"那一项
function readMdx(file) {
  const b = fs.readFileSync(file);
  let p = 0;
  const hlen = b.readUInt32BE(0);
  const headerXml = b.subarray(4, 4 + hlen).toString('utf16le');
  const header = {};
  for (const m of headerXml.matchAll(/(\w+)="([^"]*)"/g)) header[m[1]] = m[2];
  const v2 = parseFloat(header.GeneratedByEngineVersion) >= 2;
  const num = () => { const v = v2 ? Number(b.readBigUInt64BE(p)) : b.readUInt32BE(p); p += v2 ? 8 : 4; return v; };
  const enc = +header.Encrypted || 0;   // 旧版写的是 "No"
  if (enc & 1) throw new Error('词条加密（Encrypted=1）要注册码，解不了');
  const utf16 = /utf-?16/i.test(header.Encoding || '');
  // 1.x 常见 Encoding="GBK"，按 utf8 解会乱码；Node 自带 TextDecoder 支持 gbk/gb18030
  const charset = utf16 ? 'utf16le' : (/gbk|gb2312|gb18030/i.test(header.Encoding || '') ? 'gb18030' : 'utf8');
  const dec = charset === 'utf16le' ? null : (() => { try { return new TextDecoder(charset); } catch { return null; } })();
  const decode = buf => dec ? dec.decode(buf) : buf.toString('utf16le');
  p = 4 + hlen + 4;

  // 关键词区
  let nKeyBlocks, nEntries, infoSize, keyBlocksSize;
  if (v2) { nKeyBlocks = num(); nEntries = num(); num(); infoSize = num(); keyBlocksSize = num(); p += 4; }
  else { nKeyBlocks = num(); nEntries = num(); infoSize = num(); keyBlocksSize = num(); }
  let info = b.subarray(p, p + infoSize);
  p += infoSize;
  if (enc & 2) {
    const key = ripemd128(Buffer.concat([info.subarray(4, 8), Buffer.from([0x95, 0x36, 0, 0])]));
    info = Buffer.concat([info.subarray(0, 8), fastDecrypt(info.subarray(8), key)]);
  }
  if (v2) info = zlib.inflateSync(info.subarray(8));
  const width = utf16 ? 2 : 1;
  const sizes = [];
  for (let q = 0, k = 0; k < nKeyBlocks; k++) {
    if (v2) {
      q += 8;
      const fk = info.readUInt16BE(q); q += 2 + (fk + 1) * width;
      const lk = info.readUInt16BE(q); q += 2 + (lk + 1) * width;
      sizes.push([Number(info.readBigUInt64BE(q)), Number(info.readBigUInt64BE(q + 8))]); q += 16;
    } else {
      q += 4;
      const fk = info[q]; q += 1 + fk * width;
      const lk = info[q]; q += 1 + lk * width;
      sizes.push([info.readUInt32BE(q), info.readUInt32BE(q + 4)]); q += 8;
    }
  }
  const keys = [];
  for (const [sz, raw] of sizes) {
    const kb = decompressBlock(b.subarray(p, p + sz), raw);
    p += sz;
    for (let q = 0; q < kb.length;) {
      const off = v2 ? Number(kb.readBigUInt64BE(q)) : kb.readUInt32BE(q); q += v2 ? 8 : 4;
      let e = q;
      if (utf16) { while (kb[e] || kb[e + 1]) e += 2; } else { while (kb[e]) e++; }
      keys.push([off, decode(kb.subarray(q, e))]);
      q = e + width;
    }
  }
  if (keys.length !== nEntries) throw new Error(`词条数对不上 ${keys.length} / ${nEntries}`);
  void keyBlocksSize;

  // 记录区
  const nRecBlocks = num(); num(); num(); num();
  const rec = [];
  for (let k = 0; k < nRecBlocks; k++) rec.push([num(), num()]);
  const parts = [];
  for (const [c, raw] of rec) { parts.push(decompressBlock(b.subarray(p, p + c), raw)); p += c; }
  const all = Buffer.concat(parts);
  const entries = keys.map(([off, key], i) => {
    const end = i + 1 < keys.length ? keys[i + 1][0] : all.length;
    return [key, decode(all.subarray(off, end)).replace(/\0+$/, '')];
  });
  return { header, entries };
}

module.exports = { readMdx, ripemd128 };
