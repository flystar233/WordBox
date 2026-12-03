// 把几本书的读音包拼成一个读音分区：前面是目录，后面是原样的 WCAU 包
//
//   node tools/audiodir.js ox3000_af_heart n2_vv11
// 输出（本地）：firmware/mvp/.pio/local/audio.bin
//
// 目录头：'WCAD' | ver u8 | u8 n | u16 rsv | 之后 n 条记录，每条 24 字节：
//   tag 8 | 偏移 u32（从文件开头算） | 长度 u32 | 词数 u32 | 保留 u32
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..');
const out = path.join(root, 'firmware', 'mvp', '.pio', 'local');
fs.mkdirSync(out, { recursive: true });

const names = process.argv.slice(2);
if (!names.length) {
    // 默认：牛津3000 (Ava -20%) + 日语 N5-N2 (Nanami -20%)
    names.push('ox3000_ava_slow20', 'n5_nanami_slow20', 'n4_nanami_slow20', 'n3_nanami_slow20', 'n2_nanami_slow20');
}

const PART = 0x8C0000;   // 8.75 MiB（和 partitions.csv 的 audio 一致）
const HEAD = 16;   // 只有 16 字节头，记录单独拼（之前把记录区长度也算进 head 里，导致记录错位）
const packs = names.map(nm => {
    const p = path.join(root, 'data', 'audio', 'pack', nm + '.bin');
    const buf = fs.readFileSync(p);
    if (buf.toString('ascii', 0, 4) !== 'WCAU') throw new Error('不是读音包: ' + nm);
    return { nm, tag: nm.split('_')[0], buf, words: buf.readUInt32LE(12) };
});

const head = Buffer.alloc(HEAD);
head.write('WCAD', 0, 'ascii');
head[4] = 1;
head[5] = names.length;
let off = HEAD + 24 * names.length;   // 目录记录占 24*n，包从记录区后面开始
const recs = Buffer.alloc(24 * names.length);
packs.forEach((p, i) => {
    const r = i * 24;
        recs.write(p.tag.slice(0, 7), r, 'ascii');
    recs.writeUInt32LE(off, r + 8);
    recs.writeUInt32LE(p.buf.length, r + 12);
    recs.writeUInt32LE(p.words, r + 16);
    off += p.buf.length;
});
const outBuf = Buffer.concat([head, recs, ...packs.map(p => p.buf)]);
if (outBuf.length > PART) throw new Error(`读音区放不下：${outBuf.length} > ${PART}`);

fs.writeFileSync(path.join(out, 'audio.bin'), outBuf);
console.log(`读音区 ${(outBuf.length / 1024 / 1024).toFixed(2)} MB / ${(PART / 1024 / 1024).toFixed(0)} MB`);
for (const p of packs) console.log(`  ${p.tag.padEnd(8)} ${p.words} 词  ${(p.buf.length / 1024 / 1024).toFixed(2)} MB`);
