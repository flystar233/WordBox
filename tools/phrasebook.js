// 词组词典：常用英语短语（英汉双解）→ 一份独立的总词典 + 一本词书
// 用法：node tools/phrasebook.js
// 输入（data/src/phrase/，原始数据，不改）：
//   phrase.mdx   [英-汉] 常用英语短语词典（Zhu1234 2007 年版，网上流传的网友词库）
// 输出（data/books_phrase/）：
//   dict.json   总词典，一行一个词条，按字母排，行号就是词号
//   books.json  一本书：名字、词数、词号表
// 词条字段（和 data/books 一致，由 tools/dictpack.js 并进全局词库）：
//   w 词组  s 义项（最多 MAX_SENSE 个）：{p 义项号, cn 中文释义, en 英文释义, ex [英文例句, 中文翻译]}
//   bk 收在哪本书（0）
//
// 源文件是 1.2 版 MDX（GBK 编码），转制时留下几类毛病，这里逐条修：
//   · 106 处把例句里的数字染成了蓝色义项标记（break out "…in September，193<blue>9．"）；只看行首的蓝色标记
//   · 158 处红色例句标记后面其实是定义或交叉引用（come forward 的第一条）；按"英文部分是否以句末标点结尾"判断
//   · 少数义项没编号或编号是纯文本（enter into 的 "2.relate in detail"）；纯文本编号也认
//   · 词头拼错一个：fa11 away（应为 fall away），全角 ／ 和半角 / 混用，词头尾随空格
const fs = require('fs');
const path = require('path');
const { readMdx } = require('./mdx');

const root = path.resolve(__dirname, '..');
const SRC = path.join(root, 'data', 'src', 'phrase', 'phrase.mdx');
const OUT = path.join(root, 'data', 'books_phrase');
const MAX_SENSE = 3;      // 每词留几个义项（学习卡片 3 行，详解页可翻页）
const MAX_EXAMPLE = 1;    // 每个义项留几组双语例句

const CJK = /[㐀-䶿一-鿿豈-﫿]/;
const unesc = s => s
    .replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"')
    .replace(/&#39;|&apos;/g, "'").replace(/&nbsp;/g, ' ').replace(/&amp;/g, '&');
const strip = s => unesc(s.replace(/<[^>]+>/g, ''));
// 一条例句的英文部分以这些收尾才算完整句子
const SENT_END = /[.．?？!！…”"）)]$/;

// 词头：全角斜杠统一成半角，去尾随空格，修一个转制时打错的字
const HEAD_FIX = [['fa11 away', 'fall away']];
const headOf = raw => {
    let w = raw.replace(/／/g, '/').replace(/\s+/g, ' ').trim();
    for (const [a, b] of HEAD_FIX) if (w === a) w = b;
    return w;
};

// ---------- 逐行切成 定义 / 例句 ----------
// 定义和例句都可能粘在一起（"give oneself up…放任…<red>*</red>He…"），只有行首的标记可信
function tokens(html) {
    const out = [];
    for (const raw of html.split(/<br\s*\/?>/i)) {
        const line = raw.replace(/\r?\n/g, '').trim();
        if (!line) continue;
        const blue = line.match(/^<font color=blue>([^<]*)<\/font>(.*)$/i);
        if (blue) { out.push({ t: 'sense', no: blue[1].trim(), body: blue[2] }); continue; }
        const red = line.match(/^<font color=red>\*\s*<\/font>(.*)$/i);
        if (red) { out.push({ t: 'red', body: red[1] }); continue; }
        out.push({ t: 'text', body: line });
    }
    // 行内的蓝色标记是例句里的数字，还原成普通文字
    for (const o of out) o.body = o.body.replace(/<font color=blue>([^<]*)<\/font>/gi, '$1');
    return out;
}

// 一行红/文本是不是完整例句：英文部分（第一个汉字之前）以句末标点收尾
function isSentence(body) {
    const text = strip(body).replace(/[*]\s*$/, '').trim();
    const i = text.search(CJK);
    const en = (i < 0 ? text : text.slice(0, i)).trim();
    // 中文句子以数字开头时，数字会被切到英文一侧（"…the answer is 4．6除 24等于 4。"）
    return SENT_END.test(en) || SENT_END.test(en.replace(/\d+$/, '').trim());
}

// 例句 "He abandoned himself to grief．他陷于悲伤之中。" → [英文, 中文]
// divide by 那种 "…the answer is 4．6除 24等于 4。"：中文句子以数字开头，前面的 6 是中文的
function splitExample(body) {
    const text = strip(body).trim();
    const i = text.search(CJK);
    if (i < 0) return [text, ''];
    const cn = text.slice(i).trim();
    // "Stop picking at your food， Janet！" 这种没有译文，整句都是英文
    if (!CJK.test(cn)) return [text, ''];
    const en = text.slice(0, i).trim();
    // 中文句子以数字开头时，数字被切到英文一侧（"…30 years ago．30年前他离开了家乡。"）
    const m = en.match(/^(.*[.．])\s*(\d+)$/);
    if (m) return [m[1].trim(), m[2] + cn];
    return [en, cn];
}

// 定义 "give oneself up completely to a feeling or desire放任；纵情" → {en, cn}
// 46 处把例句直接粘在中文释义后面（go away；vanish离开；消失All his old friends fell away from him．老朋友…）：
// 中文段里夹着一句以大写字母开头、以句号收尾的英文，把它拆出来当例句
const GLUED = /[一-鿿]\s*([A-Z][^。．一-鿿]{15,}[.．？?])/;
// 另一种：中文释义以句号收尾，后面直接跟整句（"发脾气．The girl was on her high horse because…"）
const GLUED2 = /^([一-鿿][^。．]*)。?[．]?\s*([A-Z][\s\S]{15,}[.．？?][\s\S]*[一-鿿][\s\S]*)$/;
// 英文释义后面直接粘着例句（"…thinking he can order everyone else about．"）：
// 句号 + 空格 + 大写字母 才算句子边界
function splitDefEx(en) {
    if (CJK.test(en)) return null;
    const m = en.match(/^([\s\S]*?[.．])\s+([A-Z][\s\S]*)$/);
    if (!m) return null;
    return [m[1].trim(), m[2].trim()];
}
// 源库把下一条词条的内容粘进来了（"* apply oneself to devote oneself to…" 挂在 apply for 下面）：
// 定义行的英文以另一个词头开头，就整行丢掉——那条词在自己的词条里有
let headwords = new Set();   // 读完全部词头后填
function startsOtherHeadword(body) {
    const text = strip(body).trim();
    const i = text.search(CJK);
    const en = (i < 0 ? text : text.slice(0, i)).trim().toLowerCase();
    const words = en.split(/\s+/);
    for (let n = Math.min(6, words.length); n >= 2; n--) {
        if (headwords.has(words.slice(0, n).join(' '))) return true;
    }
    return false;
}
function splitDef(body) {
    const text = strip(body).trim();
    const m = text.match(GLUED);
    if (m) {
        const at = text.indexOf(m[1]);
        const tail = text.slice(at + m[1].length).trim();
        // 拆出来的英文后面必须是译文（以汉字开头），否则是两句英文对话，不算
        if (CJK.test(tail)) return { ...splitDef(text.slice(0, at)), ex: [m[1].trim(), tail] };
    }
    const i = text.search(CJK);
    if (i < 0) return { en: text, cn: '' };
    let en = text.slice(0, i).trim(), cn = text.slice(i).trim();
    // 英文释义 + 英文例句 + 中文译文（"being very proud…；I don't like him：…order everyone else about．不喜欢他…"）
    const split = splitDefEx(en);
    if (split && CJK.test(cn)) return { en: split[0], cn: '', ex: [split[1], cn] };
    // 中文释义 + 英文例句 + 中文译文（"发脾气．The girl was on her high horse because…非常生气。"）
    const g2 = cn.match(GLUED2);
    if (g2) return { en, cn: g2[1].trim(), ex: splitExample(g2[2].trim()) };
    // 括号跨在中英文之间（"show sudden violence in speech or behaviour（言语或行为）突然激烈"）：左括号归中文
    while (/[（(]$/.test(en)) { cn = en.slice(-1) + cn; en = en.slice(0, -1).trim(); }
    return { en, cn };
}

// 纯文本编号 "2.relate in detail；…" → { no: '2．', body: 'relate in detail；…' }
function splitPlainNumber(body) {
    const m = strip(body).match(/^\s*(\d{1,2})\s*[.．、]\s*/);
    if (!m) return null;
    // 编号后面必须紧跟英文定义，不能是句子的开头（"5天后，暴风雨停了"）
    const rest = body.replace(/^\s*\d{1,2}\s*[.．、]\s*/, '');
    if (!/^[A-Za-z“‘"（(]/.test(strip(rest))) return null;
    return { no: m[1] + '．', body: rest };
}

function parse(html) {
    const senses = [];
    let cur = null;
    const blank = () => ({ no: '', defs: [], exs: [] });
    for (const tok of tokens(html)) {
        if (tok.t === 'sense') {
            cur = blank();
            cur.no = tok.no;
            senses.push(cur);
            if (strip(tok.body)) cur.defs.push(splitDef(tok.body));
            continue;
        }
        if (tok.t === 'red') {
            // 红行要么是例句，要么是定义（come forward 第一条）；按英文部分是否成句判断
            if (!cur) { cur = blank(); senses.push(cur); }
            const plain = strip(tok.body).trim();
            // 上一行英文没写完，这一行接着写（on one's high horse 的第一条例句）
            if (cur.pendingEn) {
                const line = cur.pendingEn + ' ' + plain;
                cur.pendingEn = null;
                cur.exs.push(splitExample(line));
                continue;
            }
            // 对话式例句拆成「英文行 / 中文行」两条（with bells on）：按顺序配对
            if (/^[—－]/.test(plain)) {
                if (!CJK.test(plain)) { (cur.dialog = cur.dialog || []).push(plain); continue; }
                const en = (cur.dialog || []).shift();
                if (en) { cur.exs.push([en, plain]); continue; }
            }
            if (isSentence(tok.body)) cur.exs.push(splitExample(tok.body));
            else if (/[a-z,;]$/.test(plain) && !CJK.test(plain) && !startsOtherHeadword(tok.body)) {
                cur.pendingEn = plain;   // 英文没写完、也没有中文，下一行接着写
            } else if (!startsOtherHeadword(tok.body)) cur.defs.push(splitDef(tok.body));
            continue;
        }
        const num = splitPlainNumber(tok.body);
        if (num) {
            cur = blank();
            cur.no = num.no;
            senses.push(cur);
            cur.defs.push(splitDef(num.body));
            continue;
        }
        if (!cur) { cur = blank(); senses.push(cur); }
        if (isSentence(tok.body)) cur.exs.push(splitExample(tok.body));
        else if (!startsOtherHeadword(tok.body)) cur.defs.push(splitDef(tok.body));
    }
    return senses;
}

// 义项整理：合并同一义项的多段定义；没编号时按顺序补号
const XREF = /^[=＝]\s*[\w'’\- ]+(\s*\d+[．.]*)*$/;   // 整个义项只是 "=hang back 1．2．3．"
function tidy(senses) {
    const out = [];
    for (const s of senses) {
        const en = s.defs.map(d => d.en).filter(Boolean).join('；');
        const cn = s.defs.map(d => d.cn).filter(Boolean).join('；');
        // splitDef 从定义里拆出来的例句（粘在中文后面的那种）排在最前
        const glued = s.defs.map(d => d.ex).filter(Boolean);
        const exs = [...glued, ...s.exs].filter(([a, b]) => a && b).slice(0, MAX_EXAMPLE);
        if (!cn && XREF.test(en)) continue;
        if (!en && !cn) {
            // 只有例句的义项：例句本身就是释义（如 come forward 的第二条）
            const [a, b] = exs[0] || [];
            if (!a || !b) continue;
            out.push({ no: s.no, en: a, cn: b, ex: [] });
            continue;
        }
        // 没有中文的定义行并进上一个有中文的义项（come forward 的两段定义是同一个义项）
        const prev = out[out.length - 1];
        if (!cn && en && prev && prev.cn && !s.exs.length) {
            prev.en = [prev.en, en].filter(Boolean).join('；');
            prev.ex = prev.ex.concat(exs).slice(0, MAX_EXAMPLE);
            continue;
        }
        out.push({ no: s.no, en, cn, ex: exs });
    }
    // 编号：源文件里有编号的保留，其余按出现顺序补阿拉伯数字
    let k = 0;
    return out.map(s => {
        // 例句被折成两行的情况已在 parse 里拼好
        s.en = s.en.replace(/；{2,}/g, '；').replace(/；\s*$/, '').replace(/^；\s*/, '').trim();
        s.cn = s.cn.replace(/；{2,}/g, '；').replace(/；\s*$/, '').replace(/^；\s*/, '').trim();
        if (!s.no) s.no = (++k) + '．';
        else k = Math.max(k, parseInt(s.no, 10) || k);
        return s;
    });
}

// 选义项：源文件按常用程度排，直接取前 MAX_SENSE 个
const pickSenses = all => all.slice(0, MAX_SENSE);

// 中文里的半角括号统一成全角
const fullParen = s => s.replace(/\(/g, '（').replace(/\)/g, '）');

// ---------- 主流程 ----------
const { entries } = readMdx(SRC);
headwords = new Set(entries.map(([k]) => headOf(k).toLowerCase()));
const seen = new Map();
let droppedDup = 0;
const dict = [];
for (const [rawKey, html] of entries) {
    const w = headOf(rawKey);
    const key = w.toLowerCase();
    if (seen.has(key)) { droppedDup++; continue; }
    const senses = pickSenses(tidy(parse(html)));
    if (!senses.length) continue;
    const e = {
        w,
        s: senses.map(({ no, en, cn, ex }) => {
            const o = {};
            if (no) o.p = no;
            if (cn) o.cn = fullParen(cn);
            if (en) o.en = fullParen(en);
            if (ex.length) o.ex = [ex[0][0], fullParen(ex[0][1])];
            return o;
        }),
        bk: [0],
    };
    seen.set(key, true);
    dict.push(e);
}

dict.sort((a, b) => a.w.toLowerCase().localeCompare(b.w.toLowerCase()) || a.w.localeCompare(b.w));
const book = { id: 0, tag: 'phrase', name: '常用短语', count: dict.length, words: dict.map((_, i) => i) };

fs.mkdirSync(OUT, { recursive: true });
fs.writeFileSync(path.join(OUT, 'dict.json'), '[\n' + dict.map(e => JSON.stringify(e)).join(',\n') + '\n]\n');
fs.writeFileSync(path.join(OUT, 'books.json'), '[\n' + JSON.stringify(book) + '\n]\n');

// ---------- 报告 ----------
const withEx = dict.filter(e => e.s.some(x => x.ex)).length;
const withEn = dict.filter(e => e.s.some(x => x.en)).length;
const exCount = dict.reduce((n, e) => n + e.s.reduce((m, x) => m + (x.ex ? 1 : 0), 0), 0);
console.log(`词条 ${dict.length}（源 ${entries.length}，重复 ${droppedDup}），义项 ${dict.reduce((n, e) => n + e.s.length, 0)}，例句 ${exCount} 组`);
console.log(`有英文释义 ${withEn}，有例句 ${withEx}`);
const noCn = dict.filter(e => !e.s.some(x => x.cn));
console.log(`没有中文释义的词条 ${noCn.length}：${noCn.slice(0, 8).map(e => e.w).join(', ')}`);
const body = JSON.stringify(dict);
console.log(`dict.json ${(Buffer.byteLength(body) / 1024).toFixed(0)} KB`);
console.log('输出：data/books_phrase/dict.json、books.json');
