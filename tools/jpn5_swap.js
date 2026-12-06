// 用 okjlpt 的 N5 词表替换 data/books_ja 里的日语 N5 书
//
//   node tools/jpn5_swap.js               生成 / 覆盖 data/books_ja/
//   node tools/jpn5_swap.js --dry         只看统计，不写文件
//
// 输入：
//   data/src/jlpt/okjlpt/n5.json   okjlpt N5（805 词，中文释义 + 例句 + 词性 + 真题 + 教材出处）
//   data/src/jlpt/n4…n1.csv         其余四级的旧词表（tanos），N5 以外的书照旧
//   data/books_ja.bak_*/dict.json   旧日语总词典，用来捞非 N5 词条（小学馆释义）
//   data/src/shogakukan/nichu.mdx   小学馆日汉辞典（只在旧词典缺词时兜底）
//
// 输出：
//   data/books_ja/dict.json    总词典（词号），按读音排
//   data/books_ja/books.json   五本书：N5 来自 okjlpt，N4～N1 来自旧词表
//
// 词条字段（和 jpbook.js 的输出格式一致，下游 dictpack/examplepack/audiopack 不用改）：
//   w 写法  r 读音  alt 别名  s 义项 [{p 词性, cn 中文释义, ex [日文, 中文]}]  lv 级别  bk 书号
//   N5 词条额外带：tags 原始标签, exam 真题, books 教材出处
//
// 规则：
//   1. N5 的 805 词全部以 okjlpt 为准（释义、例句、词性）。
//   2. okjlpt 把 130 个词从 N4/N3/N2 提到了 N5 —— 那几本里要移除，避免同一个词出现在两本书。
//   3. 非 N5 词原样保留旧词典的词条和分级。
//   4. 同一个词在两个源里都有时，以 okjlpt 为准（N5 优先）。
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..');
const SRC = path.join(root, 'data', 'src');
const OUT = path.join(root, 'data', 'books_ja');
const DRY = process.argv.includes('--dry');

const LEVELS = [['n4', 'N4', 4], ['n3', 'N3', 3], ['n2', 'N2', 2], ['n1', 'N1', 1]];   // N5 单独处理
const kata2hira = s => (s || '').replace(/[ァ-ヶ]/g, c => String.fromCharCode(c.charCodeAt(0) - 0x60));

// ---------- okjlpt N5 ----------
const okjlpt = JSON.parse(fs.readFileSync(path.join(SRC, 'jlpt', 'okjlpt', 'n5.json'), 'utf8'));
console.log(`okjlpt N5：${okjlpt.length} 词`);

// ---------- 旧日语词典：给 N4～N1 提供词条 ----------
// 优先用备份（脚本可以反复跑，第二次跑时 data/books_ja 已经是新产物了，不能拿它当源）
function findOldDict() {
    const dirs = fs.readdirSync(path.join(root, 'data'))
        .filter(d => /^books_ja(\.bak_[\d.]+)?$/.test(d))
        .sort((a, b) => (b.includes('bak') ? 1 : 0) - (a.includes('bak') ? 1 : 0) || b.localeCompare(a));
    for (const d of dirs) {
        const p = path.join(root, 'data', d, 'dict.json');
        if (fs.existsSync(p)) return p;
    }
    throw new Error('找不到旧日语词典 data/books_ja*/dict.json，不能沿用 N4～N1');
}
const oldDictPath = findOldDict();
const oldDict = JSON.parse(fs.readFileSync(oldDictPath, 'utf8'));
const oldBooksPath = path.join(path.dirname(oldDictPath), 'books.json');
const oldBooks = JSON.parse(fs.readFileSync(oldBooksPath, 'utf8'));
console.log(`旧词典 ${path.relative(root, oldDictPath)}：${oldDict.length} 条，${oldBooks.length} 本`);

// 旧词条按 (写法, 读音) 建索引
const oldIndex = new Map();
for (const e of oldDict) oldIndex.set(e.w + '\u0000' + (e.r || ''), e);

// oldBooks 里每本书的词条：tag -> [旧词条]
const oldByTag = {};
for (const b of oldBooks) oldByTag[b.tag] = b.words.map(i => oldDict[i]);

// ---------- N5：从 okjlpt 构造 ----------
const n5Entries = okjlpt.map(r => {
    const e = { w: r.word, lv: 5, bk: [0] };
    // 读音原样保留，不转平假名：外来语站点给的就是片假名（アパート），
    // 读音包的键也是按这个原样算的，转换了就对不上。只有和写法不同才存。
    const reading = (r.reading || '').trim();
    if (reading && reading !== r.word) e.r = reading;
    // 义项：okjlpt 只有一个中文释义 + 一个例句
    const sense = { cn: (r.meaning || '').trim() };
    if (r.pos) sense.p = r.pos;
    if (r.example) {
        const ex = [r.example];
        if (r.exampleCn) ex.push(r.exampleCn);
        sense.ex = ex;
    }
    e.s = [sense];
    if (r.tags) e.tags = r.tags;
    if (r.exam && r.exam.length) e.exam = r.exam;
    if (r.books && r.books.length) e.books = r.books;
    if (r.id) e.oid = r.id;              // okjlpt 的 id，读音包按 id 命名时要用
    return e;
});

// okjlpt 的 N5 词，用来从其他级别里剔除。
// 必须按「写法 + 读音」精确匹配：開く(あく) 在旧 N4 里、開く(ひらく) 在 okjlpt N5 里，
// 只按写法删会把两个不同的词一起删掉。纯假名词在旧词典里没有 r 字段，按写法匹配。
const n5ByForm = new Map();     // 写法 → Set(读音)；读音用「」表示无读音
for (const e of n5Entries) {
    if (!n5ByForm.has(e.w)) n5ByForm.set(e.w, new Set());
    n5ByForm.get(e.w).add(e.r ? kata2hira(e.r) : '');
}
const movedToN5 = e => {
    const rds = n5ByForm.get(e.w);
    if (!rds) return false;
    const rd = e.r ? kata2hira(e.r) : '';
    if (rds.has(rd)) return true;
    // 旧词没有读音、新词有（或反过来）：写法是纯假名时视为同一个词
    if (!e.r && /^[぀-ヿー〜～]+$/.test(e.w)) return true;
    return false;
};

// ---------- N4～N1：旧词条，剔除被提到 N5 的 ----------
const kept = [];
const movedList = [];
for (const [tag, name, lv] of LEVELS) {
    const before = oldByTag[tag] || [];
    const es = before.filter(e => {
        if (movedToN5(e)) { movedList.push(`${e.w}(${e.r || '-'})→N5`); return false; }
        return true;
    });
    console.log(`${name}：${before.length} → ${es.length}（移除 ${before.length - es.length} 个已归入 N5 的词）`);
    kept.push({ tag, name, lv, entries: es });
}
console.log(`N5：${n5Entries.length} 词（okjlpt）`);

// ---------- 合并成总词典 ----------
// 按读音（五十音）排序，同一个读音里按写法排；N5 用 okjlpt 的，其余用旧的
const all = [...n5Entries.map(e => ({ e, book: 0 })), ...kept.flatMap((b, k) => b.entries.map(e => ({ e, book: k + 1 })))];
const sortKey = e => kata2hira(e.r || e.w);
all.sort((a, b) => sortKey(a.e).localeCompare(sortKey(b.e), 'ja') || a.e.w.localeCompare(b.e.w, 'ja'));

// 写回 bk：一个词可能在多本书里（旧数据里其实是 0 个跨书词，但保留逻辑）
const idOf = new Map();
all.forEach(({ e }, i) => {
    e.bk = e.bk && e.bk.length ? e.bk : [];
    if (!idOf.has(e)) idOf.set(e, i);
});

const dict = all.map(({ e }) => e);
// 每本书的词号
const bookWords = [[], [], [], [], []];
all.forEach(({ e, book }, i) => bookWords[book].push(i));

const booksJson = [
    { id: 0, tag: 'n5', name: 'N5', count: bookWords[0].length, words: bookWords[0] },
    ...kept.map((b, k) => ({ id: k + 1, tag: b.tag, name: b.name, count: bookWords[k + 1].length, words: bookWords[k + 1] })),
];

// ---------- 校验 ----------
const seen = new Map();
for (const b of booksJson) for (const i of b.words) {
    if (seen.has(i)) throw new Error(`词号 ${i} 出现在多本书里：${dict[i].w}`);
    seen.set(i, b.tag);
}
if (seen.size !== dict.length) throw new Error(`有 ${dict.length - seen.size} 个词不属于任何书`);
const noCn = [];
for (const e of dict) {
    if (!e.w) throw new Error('空写法');
    if (!e.s || !e.s.some(x => x.cn)) {
        // 旧词典本来就有几个只有英文释义的词（アイデア = idea），不阻断，只统计
        if (!e.en) throw new Error(`既没有中文释义也没有英文释义：${e.w}`);
        noCn.push(e.w);
    }
}
if (noCn.length) console.log(`只有英文释义、没有中文的 ${noCn.length} 词：${noCn.join(' ')}`);
// 读音必须是假名（设备上按读音算读音包的键）
const bad = dict.filter(e => /[^぀-ヿー〜～ー]/.test(kata2hira(e.r || e.w)));
if (bad.length) console.log(`读音里含非假名的 ${bad.length} 个（正常，片假名/长音以外还有别的字符）：${bad.slice(0, 5).map(e => e.w + '(' + e.r + ')').join(' ')}`);

const senseStats = dict.filter(e => (e.s || []).length > 1).length;
const exStats = dict.filter(e => (e.s || []).some(x => x.ex)).length;
console.log(`总词典 ${dict.length} 词；多义项 ${senseStats}，有例句 ${exStats}`);
console.log(`N5 词条：${dict.filter(e => e.bk.includes(0)).length}`);

if (DRY) { console.log('--dry：不写文件'); process.exit(0); }

fs.writeFileSync(path.join(OUT, 'dict.json'), '[\n' + dict.map(e => JSON.stringify(e)).join(',\n') + '\n]\n');
fs.writeFileSync(path.join(OUT, 'books.json'), '[\n' + booksJson.map(b => JSON.stringify(b)).join(',\n') + '\n]\n');
console.log('写入 data/books_ja/dict.json、books.json');
