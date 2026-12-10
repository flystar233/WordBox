"use strict";

const WordBoxData = (() => {
  // Matches the firmware list in basic_words.h.
  const basic = new Set("April December February Friday I January July June Monday November October Saturday September Sunday Thursday Tuesday Wednesday a above after all an and any apple arm at autumn baby bag banana bathroom because bed bedroom before behind below beside between bicycle big bike bird black blue boat book both bowl box boy bread brother brown bus but buy cake candy car carrot cat chair chicken classroom clock close cloud coat coffee cold come cook cookie cow cup dad desk dog door dress drink duck each ear eat egg eight eighteen eighty elephant eleven eraser every eye face father fifteen fifty finger fish five floor foot for fork forty four fourteen from garden girl go goodbye grandfather grandmother grape gray green hair hand happy hat he head hello help her hers hi him his homework horse hot house how hundred hungry if in into it its jacket juice jump kitchen knee knife leg lemon lion listen look me milk mine monkey moon mother mouth mum my near neck nine nineteen ninety no nose notebook of on one onion open or orange our ours over park peach pear pen pencil pig pink plane plate please potato purple rabbit rain rainy read red rice road roof room ruler sad salt school see sell seven seventeen seventy she sheep ship shirt shoe shop short shoulder sing sister sit six sixteen sixty skirt sky sleep small snow snowy sock some sorry soup speak spoon stand star stop strawberry street student sugar summer sun sunny sweater swim table tall taxi tea teacher ten that the their theirs them these they thirsty thirteen thirty this those thousand three tiger to today toe tomato tomorrow tongue tooth twelve twenty two umbrella under us walk wall wash water watermelon we welcome what when where which white who why wind window winter with without write yellow yes yesterday you your yours zero zoo".split(" "));
  const decoder = new TextDecoder("utf-8");
  const day = 86400000;
  const interval = [0, 0, 1, 3, 7, 15, 30, 60, 90];

  function requireData(condition, message) {
    if (!condition) throw new Error(message);
  }

  function reader(buffer) {
    const data = new DataView(buffer);
    const text = (offset, size) => decoder.decode(new Uint8Array(buffer, offset, size));
    return {
      size: data.byteLength, bytes: new Uint8Array(buffer), text,
      name: (offset, size) => text(offset, size).split("\0")[0],
      u8: offset => data.getUint8(offset),
      u16: offset => data.getUint16(offset, true),
      u32: offset => data.getUint32(offset, true)
    };
  }

  function hash(bytes, offset, length, seed = 2166136261) {
    let result = seed;
    for (let i = offset; i < offset + length; ++i) {
      result = Math.imul(result ^ bytes[i], 16777619) >>> 0;
    }
    return result;
  }

  function dictionaryHeader(dict) {
    requireData(dict.size >= 20 && dict.name(0, 4) === "WCDT" && dict.u8(4) === 1, "词典文件格式不受支持。");
    const count = dict.u32(8);
    const start = 20 + 4 * (count + 1);
    requireData(count > 0 && count <= 32768 && dict.u32(16) === 20, "词典索引不完整。");
    return { count, start, crc: dict.u32(12) };
  }

  function readEntry(dict, begin, end) {
    requireData(begin < end && end <= dict.size, "词条超出词典范围。");
    let offset = begin;
    const fields = [];
    for (let i = 0; i < 3; ++i) {
      requireData(offset < end, "词条字段不完整。");
      const size = dict.u8(offset++);
      requireData(offset + size <= end, "词条字段长度无效。");
      fields.push(dict.text(offset, size));
      offset += size;
    }
    return { head: fields[0], meaning: fields[2] };
  }

  function bookList(file, wordCount) {
    requireData(file.size >= 16 && file.name(0, 4) === "WCKB" && file.u16(4) === 1, "词书目录格式不受支持。");
    const count = file.u16(6);
    let index = 16 + count * 40;
    requireData(count > 0 && count <= 24 && index <= file.size, "词书目录不完整。");
    return Array.from({ length: count }, (_, i) => {
      const offset = 16 + i * 40;
      const length = file.u32(offset + 36);
      requireData(length > 0 && index + 4 * length <= file.size, "词书索引不完整。");
      const ids = Array.from({ length }, () => {
        const id = file.u32(index);
        index += 4;
        requireData(id < wordCount, "词书与词典的词号不匹配。");
        return id;
      });
      return { tag: file.name(offset, 8), name: file.name(offset + 8, 24), english: file.u8(offset + 32) === 0, ids };
    });
  }

  function validRound(file, offset) {
    const left = file.u8(offset + 23), passed = file.u8(offset + 24);
    return left <= 10 && left + passed <= 10 && file.u8(offset + 25) === 0 && (file.u16(offset + 20) >> left) === 0;
  }

  function readRound(file, offset) {
    return {
      cards: Array.from({ length: file.u8(offset + 23) }, (_, i) => file.u16(offset + i * 2)),
      retried: file.u16(offset + 20),
      book: file.u8(offset + 22),
      passed: file.u8(offset + 24)
    };
  }

  function sameCards(a, b) {
    return a.length === b.length && a.every((card, i) => card === b[i]);
  }

  function sameRound(a, b) {
    return a.book === b.book && a.passed === b.passed && a.retried === b.retried && sameCards(a.cards, b.cards);
  }

  function recognizeGrade(before, after, word, value, books) {
    const first = before.cards[0], left = before.cards.slice(1), retried = before.retried >> 1;
    if (before.book !== after.book || first === undefined || books[before.book]?.ids[first] !== word) return "";
    const removed = sameCards(left, after.cards) && after.retried === retried;
    if (removed && after.passed === before.passed + 1 && (value >>> 12) > 0) return "记得或已熟跳过";
    if ((value >>> 12) !== 1 || before.passed !== after.passed) return "";
    if (removed && (before.retried & 1)) return "忘了";
    const rotated = sameCards([...left, first], after.cards);
    if (rotated && after.retried === (retried | (1 << left.length))) return "忘了";
    return "";
  }

  function studyState(file, crc, count, books) {
    requireData(file.size === 0x20000, "学习分区文件应为 128 KiB。");
    const bankSize = file.size / 2;
    const headerSize = 56;
    const stateSize = count * 2;
    const candidates = [0, bankSize].filter(offset => {
      if (headerSize + stateSize > bankSize || file.u32(offset) !== 0x33534357) return false;
      return file.u32(offset + 4) === crc && file.u32(offset + 8) === count &&
        file.u16(offset + 50) === 0 && validRound(file, offset + 24) &&
        file.u32(offset + 52) === hash(file.bytes, offset + headerSize, stateSize, hash(file.bytes, offset, 52));
    });
    const events = Array.from({ length: count }, () => []);
    const records = new Map();
    if (!candidates.length && file.bytes.every(byte => byte === 0xff)) {
      return { values: new Uint16Array(count), clock: 0, epoch: 0, events, records };
    }
    requireData(candidates.length, "找不到与词典匹配的 WCS3 学习记录。请检查三份文件是否来自同一设备。");
    candidates.sort((a, b) => file.u32(b + 12) - file.u32(a + 12));
    const log = (headerSize + stateSize + 3) & ~3;
    const latest = candidates[0], older = candidates[1];
    const replay = older !== undefined && file.u32(older + 12) + 1 === file.u32(latest + 12) ? [older, latest] : [latest];
    let lastGrade = null, result;
    for (const base of replay) {
      const epoch = file.u32(base + 16);
      const generation = file.u32(base + 12);
      let clock = file.u32(base + 20);
      let round = readRound(file, base + 24);
      const values = Array.from({ length: count }, (_, i) => file.u16(base + headerSize + 2 * i));
      requireData(values.every(value => (value >>> 12) <= 8), "学习记录含未知的等级。");
      for (let offset = base + log; offset + 44 <= base + bankSize; offset += 44) {
        const id = file.u32(offset), value = file.u16(offset + 4);
        if (file.u32(offset + 40) !== hash(file.bytes, offset, 40) ||
            file.u16(offset + 6) || file.u16(offset + 38) || !validRound(file, offset + 12) ||
            (id !== 0xffffffff && (id >= count || (value >>> 12) > 8))) break;
        const next = readRound(file, offset + 12);
        const time = file.u32(offset + 8);
        clock = Math.max(clock, time);
        if (id !== 0xffffffff) {
          records.set(generation * 0x10000 + offset - base, { word: id, check: file.u32(offset + 40) });
          const kind = recognizeGrade(round, next, id, value, books);
          const restored = lastGrade?.id === id && sameRound(lastGrade.before, next) &&
            lastGrade.level === (value >>> 12) && (!lastGrade.level || (value & 4095) === Math.max(0, lastGrade.due - epoch));
          if (restored) {
            // A same-state retry may look like an undo in old logs. Omit the
            // ambiguous assessment instead of inflating the reported count.
            events[id].pop();
            lastGrade = null;
          } else if (kind) {
            events[id].push({ time, kind, bank: generation, offset: offset - base });
            lastGrade = { id, before: round, level: values[id] >>> 12, due: epoch + (values[id] & 4095) };
          } else {
            lastGrade = null;
          }
          values[id] = value;
        }
        round = next;
      }
      result = { values, clock, epoch, events };
    }
    return {
      ...result, records, banks: replay.map(base => ({ generation: file.u32(base + 12), signature: file.u32(base + 52) }))
    };
  }

  function prepare(studyBuffer, headerBuffer, booksBuffer) {
    const { count, start, crc } = dictionaryHeader(reader(headerBuffer));
    const booksFile = reader(booksBuffer);
    const books = bookList(booksFile, count);
    const state = studyState(reader(studyBuffer), crc, count, books);
    const words = {};
    const ids = [];
    for (let id = 0; id < count; ++id) {
      const value = state.values[id], level = value >>> 12, events = state.events[id];
      if (!level && !events.length) continue;
      ids.push(id);
      words[id] = { level, due: level ? state.epoch + (value & 4095) : 0 };
      if (events.length) words[id].events = events;
    }
    // The local key includes book membership/order as well as the dictionary version.
    const bookBytes = 16 + books.length * 40 + books.reduce((sum, book) => sum + book.ids.length * 4, 0);
    const snapshot = {
      format: "wordbox-stats-v2", key: [crc, hash(booksFile.bytes, 0, bookBytes)].join("-"),
      stamp: new Date().toISOString(), hour: Math.floor(state.clock / 3600), clock: state.clock,
      banks: state.banks, wordCount: count, words, ...studiedBooks(books, words)
    };
    return { ids, start, snapshot, records: state.records, sourceBooks: books, crc };
  }

  function applyHistory(prepared, buffer) {
    if (!buffer) return;
    const file = reader(buffer);
    requireData(file.size >= 4096 && file.size % 4096 === 0, "评分历史分区长度无效。");
    const sectors = [];
    for (let base = 0; base < file.size; base += 4096) {
      if (file.u32(base) === 0x31484357 && file.u32(base + 12) === prepared.crc &&
          file.u32(base + 16) === hash(file.bytes, base, 16)) {
        sectors.push({ base, sequence: file.u32(base + 4), stream: file.u32(base + 8) });
      }
    }
    sectors.sort((a, b) => a.sequence - b.sequence);
    const latest = sectors.at(-1);
    if (!latest) return;
    const typed = [];
    for (const { base, sequence, stream } of sectors) {
      if (stream !== latest.stream) continue;
      for (let offset = base + 20, slot = 0; offset + 32 <= base + 4096; offset += 32, ++slot) {
        if (file.u32(offset + 24) !== hash(file.bytes, offset, 24) || file.u16(offset + 22)) continue;
        const word = file.u16(offset + 16), action = file.u8(offset + 20);
        const bank = file.u32(offset + 8), position = file.u16(offset + 18);
        if (word >= prepared.snapshot.wordCount || action < 1 || action > 4) continue;
        const marker = file.u32(offset + 28);
        if (marker !== 0x54494d43) {
          const record = prepared.records.get(bank * 0x10000 + position);
          if (!marker || !record || record.word !== word || record.check !== file.u32(offset + 12)) continue;
        }
        typed.push({ word, action, bank, offset: position, ordinal: sequence * 128 + slot,
          time: file.u32(offset), unix: file.u32(offset + 4) || undefined });
      }
    }
    if (!typed.length) return;
    const { words } = prepared.snapshot;
    const first = typed[0];
    for (const word of Object.values(words)) {
      word.events = word.events?.filter(e => e.bank < first.bank || (e.bank === first.bank && e.offset < first.offset));
    }
    for (const { word: id, action, ...event } of typed) {
      const word = words[id] ??= { level: 0, due: 0 };
      const events = word.events ??= [];
      if (action === 4) events.pop();
      else events.push({ ...event, kind: ["", "记得", "忘了", "已熟跳过"][action] });
    }
    for (const [id, word] of Object.entries(words)) if (!hasStudied(word)) delete words[id];
    prepared.ids = Object.keys(words).map(Number);
    Object.assign(prepared.snapshot, studiedBooks(prepared.sourceBooks, words));
    prepared.snapshot.journal = { stream: latest.stream, first: first.ordinal, last: typed.at(-1).ordinal };
  }

  function addEntry(prepared, id, buffer) {
    Object.assign(prepared.snapshot.words[id], readEntry(reader(buffer), 0, buffer.byteLength));
  }

  function parse(studyBuffer, dictBuffer, booksBuffer, historyBuffer) {
    const prepared = prepare(studyBuffer, dictBuffer, booksBuffer);
    applyHistory(prepared, historyBuffer);
    const dict = reader(dictBuffer);
    requireData(prepared.start <= dict.size, "词典索引不完整。");
    for (const id of prepared.ids) {
      const begin = prepared.start + dict.u32(20 + id * 4);
      const end = prepared.start + dict.u32(24 + id * 4);
      Object.assign(prepared.snapshot.words[id], readEntry(dict, begin, end));
    }
    return prepared.snapshot;
  }

  function hasStudied(word) {
    return Boolean(word && (word.level || word.events?.length));
  }

  function learnedOnly(snapshot) {
    if (snapshot.format !== "wordbox-stats-v1") return snapshot;
    const words = {};
    snapshot.words.forEach((word, id) => { if (hasStudied(word)) words[id] = word; });
    return { ...snapshot, format: "wordbox-stats-v2", wordCount: snapshot.words.length, words, ...studiedBooks(snapshot.books, words) };
  }

  function studiedBooks(books, words) {
    const catalogIds = new Set();
    const projected = books.map(book => {
      const ids = [...new Set(book.ids)];
      for (const id of ids) catalogIds.add(id);
      return { ...book, total: ids.length, ids: ids.filter(id => Object.hasOwn(words, id)) };
    });
    return { books: projected, catalogTotal: catalogIds.size };
  }

  function validate(snapshot) {
    const legacy = snapshot?.format === "wordbox-stats-v1";
    requireData(snapshot && (legacy || snapshot.format === "wordbox-stats-v2") &&
      typeof snapshot.key === "string" && snapshot.key.length < 100 &&
      typeof snapshot.stamp === "string" && Number.isFinite(Date.parse(snapshot.stamp)) &&
      Number.isInteger(snapshot.hour) && snapshot.hour >= 0 &&
      (snapshot.clock === undefined || (Number.isInteger(snapshot.clock) && snapshot.clock >= 0)) &&
      (snapshot.banks === undefined || (Array.isArray(snapshot.banks) && snapshot.banks.length > 0 && snapshot.banks.length <= 2 &&
        snapshot.banks.every(bank => bank && Number.isInteger(bank.generation) && bank.generation >= 0 &&
          Number.isInteger(bank.signature) && bank.signature >= 0))) &&
      Array.isArray(snapshot.books) && snapshot.books.length > 0 && snapshot.books.length <= 24 &&
      snapshot.words && (legacy ? Array.isArray(snapshot.words) : typeof snapshot.words === "object" && !Array.isArray(snapshot.words)), "学习快照格式不受支持。");
    const count = legacy ? snapshot.words.length : snapshot.wordCount;
    requireData(Number.isInteger(count) && count > 0 && count <= 32768, "学习快照的词库规模无效。");
    requireData(snapshot.catalogTotal === undefined ||
      (Number.isInteger(snapshot.catalogTotal) && snapshot.catalogTotal >= 0 && snapshot.catalogTotal <= count), "词书总词数无效。");
    requireData(Object.entries(snapshot.words).every(([id, word]) => /^(0|[1-9]\d*)$/.test(id) && Number(id) < count &&
      (legacy || hasStudied(word)) && word && typeof word.head === "string" &&
      typeof word.meaning === "string" && Number.isInteger(word.level) && word.level >= 0 && word.level <= 8 &&
      Number.isInteger(word.due) && word.due >= 0 &&
      (word.events === undefined || (Array.isArray(word.events) && word.events.length <= 16384 &&
        word.events.every(event => event && Number.isInteger(event.time) && event.time >= 0 &&
          (event.bank === undefined || (Number.isInteger(event.bank) && event.bank >= 0)) &&
          (event.unix === undefined || (Number.isInteger(event.unix) && event.unix >= 1577836800 && event.unix < 4102444800)) &&
          ["忘了", "记得", "已熟跳过", "记得或已熟跳过"].includes(event.kind))))), "学习快照包含无效词条。");
    const tags = new Set();
    for (const book of snapshot.books) {
      requireData(book && typeof book.tag === "string" && book.tag && !tags.has(book.tag) &&
        typeof book.name === "string" && typeof book.english === "boolean" &&
        Array.isArray(book.ids) && book.ids.length <= count &&
        (book.total === undefined || (Number.isInteger(book.total) && book.total >= book.ids.length && book.total <= count)) &&
        book.ids.every(id => Number.isInteger(id) && id >= 0 && id < count), "学习快照包含无效词书。");
      tags.add(book.tag);
    }
    return snapshot;
  }

  function carryHistory(previous, next) {
    if (previous?.key !== next.key || !previous.banks || !next.banks) return;
    const first = next.banks[0].generation;
    const last = next.banks.at(-1).generation;
    const continuous = last >= previous.banks.at(-1).generation &&
      previous.banks.some(old => next.banks.some(bank => bank.generation === old.generation && bank.signature === old.signature));
    const sameJournal = previous.journal && next.journal && previous.journal.stream === next.journal.stream &&
      previous.journal.first <= next.journal.first && previous.journal.last <= next.journal.last;
    if (!continuous && !sameJournal) return;
    for (const [i, word] of Object.entries(next.words)) {
      // For overlapping banks, the newest replay is authoritative and can
      // remove an assessment that was undone after the previous sync.
      const isArchived = event => event.ordinal !== undefined && sameJournal ? event.ordinal < next.journal.first
        : event.ordinal === undefined && continuous && event.bank < first;
      const oldEvents = previous.words[i]?.events?.filter(isArchived) ?? [];
      const newEvents = word.events ?? [];
      const id = event => event.ordinal !== undefined ? "h" + event.ordinal : event.bank + ":" + (event.offset ?? event.time);
      if (oldEvents.length) {
        const merged = new Map([...oldEvents, ...newEvents].map(event => [id(event), event]));
        word.events = [...merged.values()].sort((a, b) => a.time - b.time || (a.ordinal ?? 0) - (b.ordinal ?? 0));
      }
    }
  }

  function summarize(words, ids, hour) {
    const total = ids.length;
    let seen = 0, mastered = 0, due = 0;
    for (const id of ids) {
      const word = words[id];
      if (!word) continue;
      if (word.level) ++seen;
      if (word.level >= 4) ++mastered;
      if (word.level && word.due <= hour) ++due;
    }
    return { total, seen, mastered, due };
  }

  function skipBasic(word, book) {
    return book.english && book.tag !== "phrase" && word && basic.has(word.head);
  }

  function scope(snapshot, tag, hideBasic) {
    const books = tag ? snapshot.books.filter(book => book.tag === tag) : snapshot.books;
    const ids = new Set();
    for (const book of books) {
      for (const id of book.ids) if (!hideBasic || !skipBasic(snapshot.words[id], book)) ids.add(id);
    }
    return [...ids];
  }

  function point(snapshot) {
    const grouped = {};
    for (const tag of ["", ...snapshot.books.map(book => book.tag)]) {
      const count = hide => summaryFor(snapshot, tag, hide);
      grouped[tag ? "book:" + tag : "all"] = [count(false), count(true)];
    }
    return { stamp: snapshot.stamp, grouped };
  }

  function summaryFor(snapshot, tag, hideBasic) {
    const stats = summarize(snapshot.words, scope(snapshot, tag, hideBasic), snapshot.hour);
    const total = tag ? snapshot.books.find(book => book.tag === tag)?.total : snapshot.catalogTotal;
    stats.total = total ?? scope(snapshot, tag, false).length;
    return stats;
  }

  function reviewBucket(word, hour) {
    if (!word?.level) return -1;
    if (word.due <= hour) return 0;
    return Math.ceil((word.due - hour) / 24);
  }

  return { parse, prepare, applyHistory, addEntry, validate, learnedOnly, hasStudied, carryHistory, summaryFor, scope, point, reviewBucket, interval, day };
})();

if (typeof module === "object" && module.exports) module.exports = WordBoxData;
