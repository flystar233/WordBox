"use strict";

const WordBoxDevice = (() => {
  const D = typeof module === "object" && module.exports ? require("./data.js") : WordBoxData;

  function asArrayBuffer(bytes) {
    return bytes.buffer.slice(bytes.byteOffset, bytes.byteOffset + bytes.byteLength);
  }

  function partitions(bytes) {
    const view = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    const result = new Map();
    for (let offset = 0; offset + 32 <= view.byteLength; offset += 32) {
      if (view.getUint16(offset, true) !== 0x50aa) break;
      const tag = String.fromCharCode(...bytes.subarray(offset + 12, offset + 28)).split("\0")[0];
      result.set(tag, { offset: view.getUint32(offset + 4, true), size: view.getUint32(offset + 8, true) });
    }
    const expected = [["dict", 0x310000, 0x200000], ["books", 0x510000, 0x40000],
      ["progress", 0xfb0000, 0x20000], ["study", 0xfe0000, 0x20000]];
    for (const [tag, offset, size] of expected) {
      const entry = result.get(tag);
      if (entry?.offset !== offset || entry?.size !== size) {
        throw new Error("设备分区表与当前词匣固件不匹配。");
      }
    }
    return result;
  }

  function wordReads(prepared, offsets, dict) {
    const spans = [];
    for (const id of prepared.ids) {
      const [low, high] = offsets.get(id);
      const start = prepared.start + low;
      const end = prepared.start + high;
      if (start >= end || end > dict.size || end - start > 4096) throw new Error("词条索引超出设备词典范围。");
      const aligned = start & ~3, alignedEnd = (end + 3) & ~3;
      const last = spans.at(-1);
      const word = { id, start, end };
      if (last && aligned <= last.end && aligned >= last.start && Math.max(last.end, alignedEnd) - last.start <= 0x40000) {
        last.end = Math.max(last.end, alignedEnd);
        last.words.push(word);
      } else {
        spans.push({ start: aligned, end: alignedEnd, words: [word] });
      }
    }
    return spans;
  }

  async function learnedOffsets(read, ids, dictOffset) {
    const regions = [];
    for (const id of ids) {
      const previous = regions.at(-1);
      if (previous && id === previous.last + 1) previous.last = id;
      else regions.push({ first: id, last: id });
    }
    const offsets = new Map();
    for (let i = 0; i < regions.length; i += 96) {
      const batch = regions.slice(i, i + 96);
      const chunks = await read(batch.map(({ first, last }) => [dictOffset + 20 + 4 * first, 4 * (last - first + 2)]));
      batch.forEach(({ first, last }, j) => {
        const bytes = chunks[j];
        const region = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
        for (let id = first; id <= last; ++id) {
          const position = 4 * (id - first);
          offsets.set(id, [region.getUint32(position, true), region.getUint32(position + 4, true)]);
        }
      });
    }
    return offsets;
  }

  async function loadStudiedWords(read, onStatus = () => {}) {
    onStatus("正在读取分区目录…");
    const [partitionBytes] = await read([[0x8000, 0x1000]]);
    const table = partitions(partitionBytes);
    const study = table.get("study"), dict = table.get("dict"), books = table.get("books");
    const history = table.get("progress");
    onStatus("正在读取学习记录与词书目录…");
    const [state, header, directory, historyBytes] = await read([[study.offset, study.size], [dict.offset, 20],
      [books.offset, books.size], [history.offset + 0x9000, history.size - 0x9000]]);
    const prepared = D.prepare(asArrayBuffer(state), asArrayBuffer(header), asArrayBuffer(directory));
    D.applyHistory(prepared, asArrayBuffer(historyBytes));
    if (!prepared.ids.length) return D.validate(prepared.snapshot);
    if (prepared.start > dict.size) throw new Error("词典索引超出设备词典范围。");
    onStatus("正在读取 " + prepared.ids.length + " 个有记录的词条…");
    const offsets = await learnedOffsets(read, prepared.ids, dict.offset);
    const spans = wordReads(prepared, offsets, dict);
    for (let i = 0; i < spans.length; i += 96) {
      const batch = spans.slice(i, i + 96);
      const contents = await read(batch.map(span => [dict.offset + span.start, span.end - span.start]));
      batch.forEach(({ start, words }, j) => {
        for (const word of words) {
          D.addEntry(prepared, word.id, asArrayBuffer(contents[j].subarray(word.start - start, word.end - start)));
        }
      });
    }
    return D.validate(prepared.snapshot);
  }

  return { loadStudiedWords };
})();

if (typeof module === "object" && module.exports) module.exports = WordBoxDevice;
