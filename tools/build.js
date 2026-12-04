// 把 README.md 生成一个独立的网站：site/index.html（样式、图都嵌在页面里，单独拷走也能看）
// 用法：node tools/build.js
// 分页：首页（面向使用者：是什么、界面、进度）+ 硬件 / PCB / 外壳 / 词库与读音 / 进度，按 README 的二级标题分到各页（见 PAGES）。
// 只实现 README 里用到的 Markdown 语法：标题、段落、表格、列表（两级）、引用、代码块、分隔线、粗体、行内代码、链接、图片、勾选框。
const fs = require('fs');
const path = require('path');

const root = path.resolve(__dirname, '..');
const out = path.join(root, 'site');

// 先重新生成布局图、画原理图，顺便拿到检查结果（布局：占位重叠、出板、FPC 翻折区；原理图：连通）
const lay = require('./layout');
const layMsg = lay.msg;
const layOk = !lay.clash.length;
const sch = require('./schematic');
const layoutSvg = fs.readFileSync(path.join(root, 'docs', 'layout.svg'), 'utf8').replace(/<\?xml[^>]*>/, '');

// 页面：re 匹配 README 的二级标题
const PAGES = [
  { id: 'home', name: '首页' },
  { id: 'hw', name: '硬件', re: /主要参数|框图|原理图|功耗|GPIO/, desc: '主要参数、框图、原理图、功耗和 GPIO 分配' },
  { id: 'pcb', name: 'PCB', re: /布局|BOM/, desc: '嘉立创 EDA 布局、层叠、走线要点和物料清单' },
  { id: 'case', name: '外壳', re: /外壳/, desc: '3D 打印外壳：三按键版和拨杆版，结构、装配和打印' },
  { id: 'data', name: '词库与读音', re: /词库|读音/, desc: '英语、日语词库，字库，Flash 分区，屏幕界面和读音' },
  { id: 'todo', name: '进度', re: /待定/, desc: '还没做完的事，按阶段分组' },
];

const esc = s => s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
const attr = s => esc(s).replace(/"/g, '&quot;');
const slug = t => t.replace(/<[^>]+>/g, '').trim().replace(/[\s：:（）()、，,。.·/]+/g, '-').replace(/^-|-$/g, '');
const dataUri = src => {
  const f = path.join(root, src);
  const type = { '.png': 'image/png', '.jpg': 'image/jpeg', '.svg': 'image/svg+xml' }[path.extname(f).toLowerCase()];
  if (!type || !fs.existsSync(f)) throw new Error('README 里的图片找不到：' + src);
  return `data:${type};base64,${fs.readFileSync(f).toString('base64')}`;
};

// 页内的布局图锚点；README 里指向 docs/layout.svg 的链接都改成跳到这张图
const FIG_ID = '布局图';
function inline(text) {
  const codes = [];
  let s = esc(text).replace(/`([^`]+)`/g, (_, c) => { codes.push(c); return `\u0000${codes.length - 1}\u0000`; });
  // 图片 ![说明](docs/xx.png)：转成 base64 嵌在页面里；点开能放大
  s = s.replace(/!\[([^\]]*)\]\(([^)]+)\)/g, (_, alt, src) =>
    `<figure class="shot" data-zoom data-cap="${attr(alt)}"><img alt="${attr(alt)}" src="${dataUri(src)}"><figcaption>${alt}</figcaption></figure>`);
  s = s.replace(/\[([^\]]+)\]\(([^)]+)\)/g, (_, t, href) => {
    if (/(^|\/)layout\.svg$/.test(href)) return `<a href="#${FIG_ID}">${/layout\.svg$/.test(t) ? '布局图' : t}</a>`;
    const ext = /^https?:/.test(href) ? ' target="_blank" rel="noopener"' : '';
    return `<a href="${href}"${ext}>${t}</a>`;
  });
  s = s.replace(/\*\*([^*]+)\*\*/g, '<strong>$1</strong>');
  s = s.replace(/★/g, '<span class="star" title="要等规格书或实物再定">★</span>');
  s = s.replace(/\u0000(\d+)\u0000/g, (_, i) => `<code>${codes[+i]}</code>`);
  return s;
}

function render(md, afterH2) {
  const lines = md.replace(/\r/g, '').split('\n');
  const html = [];
  const toc = [];
  let i = 0;
  while (i < lines.length) {
    const line = lines[i];
    if (/^```/.test(line)) {
      const buf = [];
      i++;
      while (i < lines.length && !/^```/.test(lines[i])) buf.push(lines[i++]);
      i++;
      html.push(`<pre><code>${esc(buf.join('\n'))}</code></pre>`);
      continue;
    }
    let m;
    if ((m = /^(#{1,4})\s+(.*)$/.exec(line))) {
      const lv = m[1].length;
      const plain = m[2].replace(/^\d+(?:\.\d+)*\.?\s+/, '');          // 网页分页后不显示章节号
      const id = slug(inline(plain));
      const txt = inline(plain);
      if (lv === 2 || lv === 3) toc.push({ id, lv, txt: txt.replace(/<[^>]+>/g, '') });
      html.push(`<h${lv} id="${id}">${txt}</h${lv}>`);
      if (lv === 2 && afterH2) html.push(afterH2(m[2]));
      i++;
      continue;
    }
    if (/^---+\s*$/.test(line)) { html.push('<hr>'); i++; continue; }
    if (/^\|/.test(line)) {
      const rows = [];
      while (i < lines.length && /^\|/.test(lines[i])) rows.push(lines[i++]);
      const cells = r => r.trim().replace(/^\||\|$/g, '').split('|').map(c => c.trim());
      const head = cells(rows[0]);
      const body = rows.slice(2).map(cells);
      html.push('<div class="tbl"><table><thead><tr>' + head.map(c => `<th>${inline(c)}</th>`).join('') +
        '</tr></thead><tbody>' + body.map(r => '<tr>' + r.map(c => `<td>${inline(c)}</td>`).join('') + '</tr>').join('') + '</tbody></table></div>');
      continue;
    }
    if (/^>/.test(line)) {
      const buf = [];
      while (i < lines.length && /^>/.test(lines[i])) buf.push(lines[i++].replace(/^>\s?/, ''));
      html.push(`<blockquote>${buf.filter(b => b.trim()).map(b => `<p>${inline(b)}</p>`).join('')}</blockquote>`);
      continue;
    }
    if (/^\s*([-*]|\d+\.)\s+/.test(line)) {
      // 两级列表：缩进 2 个及以上空格的是子项
      const items = [];
      while (i < lines.length && (/^\s*([-*]|\d+\.)\s+/.test(lines[i]) || (/^\s{2,}\S/.test(lines[i]) && items.length))) {
        const l = lines[i++];
        const lm = /^(\s*)([-*]|\d+\.)\s+(.*)$/.exec(l);
        if (!lm) { items[items.length - 1].text += ' ' + l.trim(); continue; }
        items.push({ sub: lm[1].length >= 2, ordered: /\d/.test(lm[2]), text: lm[3] });
      }
      const li = t => {
        const cb = /^\[( |x)\]\s+/.exec(t);
        return cb ? `<li class="task${cb[1] === 'x' ? ' done' : ''}"><span class="box">${cb[1] === 'x' ? '✓' : ''}</span><span>${inline(t.slice(cb[0].length))}</span>` : `<li>${inline(t)}`;
      };
      const tag = items[0].ordered ? 'ol' : 'ul';
      let h = `<${tag}${/^\[[ x]\]/.test(items[0].text) ? ' class="tasks"' : ''}>`, open = false;
      items.forEach((it, k) => {
        if (it.sub) {
          if (!open) { h += '<ul>'; open = true; }
          h += li(it.text) + '</li>';
        } else {
          if (open) { h += '</ul>'; open = false; }
          if (k > 0) h += '</li>';
          h += li(it.text);
        }
      });
      if (open) h += '</ul>';
      h += `</li></${tag}>`;
      html.push(h);
      continue;
    }
    if (!line.trim()) { i++; continue; }
    const buf = [];
    while (i < lines.length && lines[i].trim() && !/^(#{1,4}\s|\||>|```|---+\s*$|\s*([-*]|\d+\.)\s)/.test(lines[i])) buf.push(lines[i++]);
    const para = buf.join(' ').trim();
    if (/^(<figure[^]*?<\/figure>\s*)+$/.test(inline(para))) { html.push(`<div class="shots">${inline(para)}</div>`); continue; }   // 只有图的段落：排成网格
    // 整段只有一个粗体短语（"**电源**"）的，是小节内的段头
    html.push(/^\*\*[^*]+\*\*[:：]?$/.test(para) ? `<p class="runin">${inline(para)}</p>` : `<p>${inline(para)}</p>`);
  }
  return { html: html.join('\n'), toc };
}

// 布局那一节的标题下面直接放布局图和检查结果
const layCheck = l => `<blockquote class="${l.clash.length ? 'warn' : 'ok'}"><p>${!l.clash.length ? `布局检查通过：${l.msg.replace(/^layout OK, (\d+) parts$/, '$1 个器件和焊盘')}取自嘉立创 EDA 导出（${l.E.source.imported}）；定位孔禁布圈里没有器件，电池、喇叭下面没有超高的器件，除 USB 座和侧按键外没有伸出板边。` : `布局检查有问题：${esc(l.msg)}`}</p><p>USB-C 口：座子前沿伸出左板边 ${l.usb.front}mm，${l.usb.advice}。</p></blockquote>`;
const layOne = (svg, cap, id) => `<figure class="sheet"${id ? ` id="${id}"` : ''}><div class="paper" data-zoom data-cap="${attr(cap)}">${svg}</div><figcaption>${cap}（嘉立创 EDA 实际坐标，看元件面）· 鼠标停在器件上看型号 · 点图放大</figcaption></figure>`;
// 备选的拨杆版（tools/layout.js 生成 docs/layout-jog.svg）：和原理图拨杆版对位号
const jogSch = (sch.variants || []).find(v => v.key === 'jog');
const jogRefs = lay.jog ? lay.jog.P.map(q => q[0]) : [];
const jogDiff = jogSch && lay.jog ? [['原理图有、布局图没摆', jogSch.refs.filter(r => !jogRefs.includes(r))], ['布局图有、原理图没有', jogRefs.filter(r => !jogSch.refs.includes(r))]].filter(([, l]) => l.length) : [];
const jogRefNote = !lay.jog ? '布局、BOM 按主版本（三按键版）对表。'
  : jogDiff.length ? '和拨杆版布局对位号有出入：' + jogDiff.map(([k, l]) => `${k} ${l.join('、')}`).join('；') + '。'
    : `和拨杆版布局图的 ${jogRefs.length} 个位号一一对应；BOM 表按主版本（三按键版）。`;
const figure = !lay.jog ? layOne(layoutSvg, 'PCB 布局（元件面）', FIG_ID) + layCheck(lay)
  : `<div class="cadbox" id="${FIG_ID}"><div class="seg" role="tablist" aria-label="按键版本"><button role="tab" aria-selected="true" data-v="main"><b>三个侧按键</b></button><button role="tab" aria-selected="false" data-v="jog"><b>TM-2023 拨杆版</b></button></div>
<div class="cadset" data-v="main">${layOne(layoutSvg, 'PCB 布局 · 三个侧按键（元件面）')}${layCheck(lay)}</div>
<div class="cadset" data-v="jog" hidden>${layOne(lay.jog.svg, 'PCB 布局 · TM-2023 拨杆版（元件面）')}${layCheck(lay.jog)}</div></div>`;
// BOM 表的位号（第一列；"C22～C26" 这类范围展开，"、" 分隔）
function bomRefs(md) {
  const refs = [];
  let inBom = false;
  md.split('\n').forEach(l => {
    if (!/^\|/.test(l)) { inBom = false; return; }
    const c0 = l.split('|')[1].trim();
    if (c0 === '位号') { inBom = true; return; }
    if (!inBom || /^-+$/.test(c0) || c0 === '—') return;
    c0.split('、').forEach(r => {
      const m = /^([A-Z]+)(\d+)～(?:[A-Z]+)?(\d+)$/.exec(r.trim());
      if (m) for (let k = +m[2]; k <= +m[3]; k++) refs.push(m[1] + k); else refs.push(r.trim());
    });
  });
  return refs;
}
// 三边对表：原理图、布局图、BOM 的位号一一对应（拆分硬件文档后优先读 docs/hardware.md）
const hwDoc = path.join(root, 'docs', 'hardware.md');
const md = fs.readFileSync(fs.existsSync(hwDoc) ? hwDoc : path.join(root, 'README.md'), 'utf8').replace(/\r/g, '');
const bom = bomRefs(md), layRefs = lay.P.map(q => q[0]), schRefs = Object.keys(sch.parts);
const chk = sch.check(bom);
const diff = (a, b) => a.filter(r => !b.includes(r));
const issues = [
  ['只接了一端的网络', chk.single], ['导线问题', chk.problems],
  ['原理图有、BOM 没有', diff(schRefs, bom)], ['BOM 有、原理图没有', diff(bom, schRefs)], ['BOM 里位号重复', bom.filter((r, i) => bom.indexOf(r) !== i)],
  ['原理图有、布局图没摆', diff(schRefs, layRefs)], ['布局图有、原理图没有', diff(layRefs, schRefs)]
].filter(([, l]) => l.length);
const schOk = !issues.length;
const schCap = (sh, i) => `原理图 ${i + 1} / ${sch.sheets.length} · ${sh.title}`;
const schOne = (cap, svg) => `<figure class="sheet"><div class="paper" data-zoom data-cap="${attr(cap)}">${svg}</div><figcaption>${cap} · 鼠标移到导线上，同一网络在所有图里高亮 · 点图放大</figcaption></figure>`;
// 有备选版本的图（按键：三个侧按键 / TM-2023 拨杆）做成可切换的，和外壳版本切换一样
const altNote = v => {
  const c = v.check(), bad = [...c.single, ...c.problems];
  const swap = [v.removed.length && `去掉 ${v.removed.join('、')}`, v.changed.length && `${v.changed.join('、')} 换成新器件`, v.added.length && `加上 ${v.added.join('、')}`].filter(Boolean).join('，');
  return bad.length ? `${v.name}检查有问题：${bad.join('、')}`
    : `${v.name}：${swap}，其余几张图不变；整套 ${c.parts} 个器件、${c.nets} 个网络全部连通。${jogRefNote}`;
};
const schSheet = (sh, i) => {
  const vs = (sch.variants || []).filter(v => v.idx === i);
  if (!vs.length) return schOne(schCap(sh, i), sch.svgs[i]);
  const all = [{ key: 'main', name: '三个侧按键', svg: sch.svgs[i], title: sh.title }, ...vs];
  return `<div class="cadbox"><div class="seg" role="tablist" aria-label="按键版本">${all.map((v, k) => `<button role="tab" aria-selected="${!k}" data-v="${v.key}"><b>${esc(v.name)}</b></button>`).join('')}</div>
${all.map((v, k) => `<div class="cadset" data-v="${v.key}"${k ? ' hidden' : ''}>${k ? `<p class="cadsub">${esc(altNote(v))}</p>` : ''}${schOne(`原理图 ${i + 1} / ${sch.sheets.length} · ${v.title}`, v.svg)}</div>`).join('\n')}</div>`;
};
const schFig = sch.sheets.map(schSheet).join('\n')
  + `<blockquote class="${schOk ? 'ok' : 'warn'}"><p>${schOk
    ? `原理图检查通过：${chk.parts} 个器件、${chk.nets} 个网络，全部连通，导线两端网络一致；原理图、布局图、BOM 三边的位号一一对应（${bom.length} 个）。`
    : '原理图检查有需要处理的项：'}</p></blockquote>`
  + (schOk ? '' : '<ul>' + issues.map(([k, l]) => `<li>${k}：${esc(l.join('、'))}</li>`).join('') + '</ul>');
const afterH2 = h => (/布局/.test(h) ? figure : /原理图/.test(h) ? schFig : '');

// ───────── 拆 README：标题、开头的说明、各个二级章节 ─────────
const lines = md.split('\n');
const h1 = lines.find(l => /^# /.test(l)).replace(/^#\s+/, '');
const firstH2 = lines.findIndex(l => /^## /.test(l));
const intro = lines.slice(lines.findIndex(l => /^# /.test(l)) + 1, firstH2);
const status = (intro.find(l => /状态：/.test(l)) || '').replace(/^>\s*/, '').replace(/^状态：/, '').replace(/打 ★.*$/, '').trim();
const lead = intro.filter(l => l.trim() && !/^>/.test(l)).join(' ').trim();
const sections = [];
lines.slice(firstH2).forEach(l => {
  if (/^## /.test(l)) sections.push({ title: l.replace(/^##\s+/, ''), body: [l] });
  else sections[sections.length - 1].body.push(l);
});
const sectionOf = re => sections.filter(s => re.test(s.title));
const subsection = (sec, re) => {                     // 二级章节里某个三级小节的正文
  if (!sec) return '';
  const b = sec.body, a = b.findIndex(l => /^### /.test(l) && re.test(l));
  if (a < 0) return '';
  const e = b.findIndex((l, k) => k > a && /^##+ /.test(l));
  return b.slice(a + 1, e < 0 ? b.length : e).join('\n');
};

// ───────── 外壳：3D 视图卡片（enclosure_cad.py 生成的 docs/enclosure/<版本>/enclosure-3d.json），三按键版 / 拨杆版切换 ─────────
const cad = [['3key', '三按键版', 'enclosure/3key/enclosure-3d.json'], ['jog', '拨杆版', 'enclosure/jog/enclosure-3d.json']]
  .filter(([, , f]) => fs.existsSync(path.join(root, 'docs', f)))       // 拨杆版外壳（enclosure_cad.py --jog）生成了才显示
  .map(([k, name, f]) => ({ k, name, ...JSON.parse(fs.readFileSync(path.join(root, 'docs', f), 'utf8')) }));
const sizeTxt = s => `${s[0].toFixed(1)} × ${s[1]} × ${s[2]}mm`;
const cadCard = v => {
  const kind = /剖面/.test(v.name) ? ' wide' : /端$/.test(v.name) ? ' end' : '';
  return `<figure class="cadcard${kind}"><div class="paper cadpic" data-zoom data-cap="${attr(v.name + ' · ' + v.cap)}">${v.svg}</div><figcaption><b>${esc(v.name)}</b><span>${esc(v.cap)}</span></figcaption></figure>`;
};
const cadGallery = `<div class="cadbox">
<div class="seg" role="tablist" aria-label="外壳版本">${cad.map((c, i) => `<button role="tab" aria-selected="${i === 0}" data-v="${c.k}"><b>${c.name}</b><span>${sizeTxt(c.size)}</span></button>`).join('')}</div>
${cad.map((c, i) => `<div class="cadset" data-v="${c.k}"${i ? ' hidden' : ''}><p class="cadsub">${esc(c.title)}</p><div class="cadgrid">${c.views.map(cadCard).join('')}</div></div>`).join('\n')}
</div>`;

// ───────── 各页正文 ─────────
const pageHtml = {}, pageToc = {};
PAGES.filter(p => p.re).forEach(p => {
  const secs = sectionOf(p.re);
  // 只有一个章节的页面，页头已经是标题了，正文里不再重复这一节的二级标题
  let mdp = secs.length === 1 ? secs[0].body.slice(1).join('\n') : secs.map(s => s.body.join('\n')).join('\n\n');
  // 外壳页：README 里的两张总览图换成可切换的视图卡片
  if (p.id === 'case') {
    let first = true;
    mdp = mdp.replace(/^!\[[^\]]*\]\(docs\/enclosure\/[^)]*\.svg\)[ \t]*$/gm, () => (first ? (first = false, '[[CAD]]') : ''));
  }
  const r = render(mdp, afterH2);
  pageHtml[p.id] = r.html.replace('<p>[[CAD]]</p>', cadGallery);
  pageToc[p.id] = r.toc;
});

// ───────── 首页 ─────────
const books = d => JSON.parse(fs.readFileSync(path.join(root, d, 'books.json'), 'utf8'));
const uniq = bs => new Set(bs.flatMap(b => b.words)).size;
const en = books('data/books'), ja = books('data/books_ja');
const months = [...md.matchAll(/约 \*\*(\d+) 个月\*\*/g)].map(m => +m[1]);
const life = months.length ? `${Math.min(...months)}～${Math.max(...months)}` : '—';
const devSize = cad[0].size;                     // 首页写主版本（三按键版）的尺寸
const stats = [
  ['2.13', '寸', '全反射屏', '不用背光，像纸一样看，屏亮着也只要十几微安'],
  [uniq(en).toLocaleString(), '词', '英语', `${en.length} 本：${en.map(b => b.name).join('、')}`],
  [uniq(ja).toLocaleString(), '词', '日语', `JLPT ${ja.map(b => b.name).join(' / ')}，带中文释义和例句`],
  ['念', '', '每个词都会读', '英语、日语读音提前合成好，长按"上"播放'],
  [life, '个月', '一次充电', '按功耗估算；USB-C 充电'],
  [`${Math.round(devSize[0])} × ${Math.round(devSize[1])} × ${Math.round(devSize[2])}`, 'mm', '卡片大小', '三个侧按键：上、菜单、下'],
];
// 界面：屏幕演示的图和按键表
const dataSec = sectionOf(/词库/)[0];
const screensMd = subsection(dataSec, /屏幕演示/);
const shots = [...screensMd.matchAll(/!\[([^\]]*)\]\(([^)]+)\)/g)].map(m => ({ alt: m[1], src: m[2] }));
const keyTable = (screensMd.match(/^\|[^\n]*\|\s*$(\n^\|[^\n]*\|\s*$)+/m) || [''])[0];
// 进度：待定一节按段头分组
const todoSec = sectionOf(/待定/)[0];
const groups = [];
(todoSec ? todoSec.body : []).forEach(l => {
  const g = /^\*\*([^*]+)\*\*\s*$/.exec(l);
  if (g) groups.push({ name: g[1], open: [], done: 0 });
  const t = /^\s*[-*]\s+\[( |x)\]\s+(.*)$/.exec(l);
  if (t) {
    if (!groups.length) groups.push({ name: '其他', open: [], done: 0 });
    if (t[1] === 'x') groups[groups.length - 1].done++; else groups[groups.length - 1].open.push(t[2]);
  }
});
const heroView = cad.find(c => c.k === '3key').views.find(v => /正面/.test(v.name)) || cad[0].views[0];
const plain = t => inline(t).replace(/<[^>]+>/g, '');
const home = `
<div class="hero">
  <div class="hero-text">
    ${status ? `<p class="pill"><span class="dot"></span>${esc(status)}</p>` : ''}
    <h1>${esc(h1.replace(/（.*$/, ''))}<small>${esc((h1.match(/（(.*)）/) || ['', ''])[1])}</small></h1>
    <p class="lead">${inline(lead)}</p>
    <div class="cta"><a class="btn" href="#界面">看看界面</a><a class="btn ghost" href="#case">外壳和装配</a></div>
  </div>
  <figure class="hero-art"><div class="paper cadpic" data-zoom data-cap="${attr(heroView.name)}">${heroView.svg}</div></figure>
</div>
<div class="stats">${stats.map(([n, u, t, d]) => `<div class="stat"><div class="num">${esc(n)}<small>${esc(u)}</small></div><b>${esc(t)}</b><p>${esc(d)}</p></div>`).join('')}</div>

<h2 id="界面">界面</h2>
<p class="sec-lead">屏横着用，250 × 122 黑白。下面是用词库里的真实词条画的演示图，点开能放大。</p>
<div class="shots big">${shots.map(s => `<figure class="shot" data-zoom data-cap="${attr(s.alt)}"><img alt="${attr(s.alt)}" src="${dataUri(s.src)}"><figcaption>${esc(s.alt)}</figcaption></figure>`).join('')}</div>

<h2 id="怎么按">怎么按</h2>
<p class="sec-lead">三个侧按键，短按、长按各一个功能。背单词时一路按"下"，不认识的长按一下。</p>
${keyTable ? render(keyTable).html : ''}

<h2 id="项目进度">项目进度</h2>
<p class="sec-lead">${esc(status || '')}还没做完的事 ${groups.reduce((n, g) => n + g.open.length, 0)} 项，按阶段分组。</p>
<div class="groups">${groups.map(g => `<a class="group" href="#todo"><div class="ghead"><b>${esc(g.name)}</b><span>${g.open.length} 项</span></div><ul>${g.open.slice(0, 3).map(t => `<li>${esc(plain(t))}</li>`).join('')}${g.open.length > 3 ? `<li class="more">还有 ${g.open.length - 3} 项…</li>` : ''}</ul></a>`).join('')}</div>

<h2 id="详细资料">详细资料</h2>
<div class="cards">${PAGES.filter(p => p.re).map(p => `<a class="card" href="#${p.id}"><b>${p.name}</b><p>${p.desc}</p><span class="go">→</span></a>`).join('')}</div>`;

// ───────── 拼页面 ─────────
const css = fs.readFileSync(path.join(__dirname, 'style.css'), 'utf8');
const stamp = new Date().toISOString().slice(0, 10);
const tocHtml = t => t.length ? `<aside class="toc" aria-label="本页目录"><b>本页</b>${t.map(x => `<a class="l${x.lv}" href="#${x.id}">${esc(x.txt)}</a>`).join('')}</aside>` : '';
const pagesHtml = PAGES.map(p => p.id === 'home'
  ? `<section class="page home" id="p-home" data-page="home">${home}</section>`
  : `<section class="page" id="p-${p.id}" data-page="${p.id}" hidden>
<header class="page-head"><h1>${p.name}</h1><p>${p.desc}</p></header>
<div class="page-grid${pageToc[p.id].length ? '' : ' solo'}"><article class="doc">${pageHtml[p.id]}</article>${tocHtml(pageToc[p.id])}</div>
</section>`).join('\n');

const script = `<script>
(function () {
  var pages = [].slice.call(document.querySelectorAll('.page'));
  var tabs = [].slice.call(document.querySelectorAll('.nav a'));
  var reduce = matchMedia('(prefers-reduced-motion: reduce)').matches;
  var cur = null;
  function show(id, target) {
    if (cur !== id) {
      pages.forEach(function (p) { var on = p.dataset.page === id; p.hidden = !on; if (on && !reduce) { p.classList.remove('enter'); void p.offsetWidth; p.classList.add('enter'); } });
      tabs.forEach(function (a) { if (a.dataset.page === id) a.setAttribute('aria-current', 'page'); else a.removeAttribute('aria-current'); });
      cur = id;
      var t = document.querySelector('.page[data-page="' + id + '"] .page-head h1, .page[data-page="' + id + '"] .hero h1');
      document.title = (id === 'home' ? '' : (t ? t.textContent + ' · ' : '')) + '${esc(h1.replace(/（.*$/, ''))}';
    }
    if (target) requestAnimationFrame(function () { target.scrollIntoView({ behavior: reduce ? 'auto' : 'smooth', block: 'start' }); });
    else scrollTo(0, 0);
    spy();
  }
  function route() {
    var h = decodeURIComponent(location.hash.slice(1)) || 'home';
    if (document.getElementById('p-' + h)) return show(h);
    var el = document.getElementById(h), pg = el && el.closest('.page');
    if (pg) show(pg.dataset.page, el); else show('home');
  }
  addEventListener('hashchange', route);
  // 本页目录：标出当前读到的小节
  function spy() {
    var page = document.querySelector('.page:not([hidden])'); if (!page) return;
    var links = [].slice.call(page.querySelectorAll('.toc a')), k = -1;
    links.forEach(function (a, i) { var h = document.getElementById(decodeURIComponent(a.hash.slice(1))); if (h && h.getBoundingClientRect().top < 140) k = i; });
    links.forEach(function (a, i) { if (i === Math.max(k, 0)) a.setAttribute('aria-current', 'location'); else a.removeAttribute('aria-current'); });
    document.body.classList.toggle('scrolled', scrollY > 8);
  }
  addEventListener('scroll', spy, { passive: true });
  // 外壳版本切换
  document.querySelectorAll('.cadbox').forEach(function (box) {
    var btns = [].slice.call(box.querySelectorAll('.seg button'));
    btns.forEach(function (b) { b.addEventListener('click', function () {
      btns.forEach(function (x) { x.setAttribute('aria-selected', String(x === b)); });
      box.querySelectorAll('.cadset').forEach(function (s) { s.hidden = s.dataset.v !== b.dataset.v; });
    }); });
  });
  // 原理图：鼠标移到导线或标签上，同一网络在所有图里高亮
  document.addEventListener('mouseover', function (e) {
    var g = e.target.closest && e.target.closest('svg.gen'); if (!g) return;
    var n = e.target.closest('[data-net]'), net = n && n.getAttribute('data-net');
    document.querySelectorAll('svg.gen [data-net]').forEach(function (x) { x.classList.toggle('hl', !!net && x.getAttribute('data-net') === net); });
  });
  // 主题：跟随系统，也可以手动切
  var themeBtn = document.querySelector('.theme');
  try { var saved = localStorage.getItem('wc-theme'); if (saved) document.documentElement.dataset.theme = saved; } catch (e) {}
  themeBtn.addEventListener('click', function () {
    var dark = document.documentElement.dataset.theme ? document.documentElement.dataset.theme === 'dark' : matchMedia('(prefers-color-scheme: dark)').matches;
    var next = dark ? 'light' : 'dark';
    document.documentElement.dataset.theme = next;
    try { localStorage.setItem('wc-theme', next); } catch (e) {}
  });
  // 看大图：点图打开，滚轮缩放（以鼠标为中心）、拖动平移、双击放大 / 复原，双指缩放，Esc 关
  var lb = document.getElementById('lb'), stage = lb.querySelector('.lb-stage'), cap = lb.querySelector('.lb-cap'), item = null, last = null;
  var s = 1, tx = 0, ty = 0;
  function apply() { if (item) item.style.transform = 'translate(' + tx + 'px,' + ty + 'px) scale(' + s + ')'; }
  function zoomAt(k, cx, cy) { var ns = Math.min(16, Math.max(0.6, s * k)); k = ns / s; tx = cx - (cx - tx) * k; ty = cy - (cy - ty) * k; s = ns; apply(); }
  function center(e) { var r = stage.getBoundingClientRect(); return [e.clientX - r.left - r.width / 2, e.clientY - r.top - r.height / 2]; }
  function open(src, text) {
    last = document.activeElement;
    stage.innerHTML = ''; item = document.createElement('div'); item.className = 'lb-item';
    var c = src.cloneNode(true); c.removeAttribute('id'); item.appendChild(c); stage.appendChild(item);
    cap.textContent = text || ''; s = 1; tx = 0; ty = 0; apply();
    lb.hidden = false; document.body.classList.add('lb-on'); lb.querySelector('.lb-close').focus();
  }
  function close() { lb.hidden = true; document.body.classList.remove('lb-on'); stage.innerHTML = ''; item = null; if (last) last.focus(); }
  document.addEventListener('click', function (e) {
    var z = e.target.closest('[data-zoom]'); if (!z || lb.contains(z)) return;
    var src = z.querySelector(':scope > svg, :scope > img') || z.querySelector('svg, img'); if (src) open(src, z.dataset.cap);
  });
  document.querySelectorAll('[data-zoom]').forEach(function (z) {
    z.tabIndex = 0; z.setAttribute('role', 'button'); z.setAttribute('aria-label', '放大看：' + (z.dataset.cap || '图'));
    z.addEventListener('keydown', function (e) { if (e.key === 'Enter' || e.key === ' ') { e.preventDefault(); z.click(); } });
  });
  lb.querySelector('.lb-close').addEventListener('click', close);
  lb.querySelector('.lb-in').addEventListener('click', function () { zoomAt(1.4, 0, 0); });
  lb.querySelector('.lb-out').addEventListener('click', function () { zoomAt(1 / 1.4, 0, 0); });
  lb.querySelector('.lb-fit').addEventListener('click', function () { s = 1; tx = 0; ty = 0; apply(); });
  stage.addEventListener('wheel', function (e) { e.preventDefault(); var c = center(e); zoomAt(Math.exp(-e.deltaY * 0.0016), c[0], c[1]); }, { passive: false });
  stage.addEventListener('dblclick', function (e) { var c = center(e); if (s > 1.05) { s = 1; tx = 0; ty = 0; apply(); } else zoomAt(2.5, c[0], c[1]); });
  var pts = {}, pinch = 0;
  stage.addEventListener('pointerdown', function (e) { stage.setPointerCapture(e.pointerId); pts[e.pointerId] = [e.clientX, e.clientY]; stage.classList.add('drag'); });
  stage.addEventListener('pointermove', function (e) {
    var p = pts[e.pointerId]; if (!p) return;
    var ids = Object.keys(pts);
    if (ids.length === 2) {
      var o = pts[ids[0] == e.pointerId ? ids[1] : ids[0]], d = Math.hypot(e.clientX - o[0], e.clientY - o[1]);
      if (pinch) { var r = stage.getBoundingClientRect(); zoomAt(d / pinch, (e.clientX + o[0]) / 2 - r.left - r.width / 2, (e.clientY + o[1]) / 2 - r.top - r.height / 2); }
      pinch = d;
    } else { tx += e.clientX - p[0]; ty += e.clientY - p[1]; apply(); }
    pts[e.pointerId] = [e.clientX, e.clientY];
  });
  function up(e) { delete pts[e.pointerId]; pinch = 0; if (!Object.keys(pts).length) stage.classList.remove('drag'); }
  stage.addEventListener('pointerup', up); stage.addEventListener('pointercancel', up);
  document.addEventListener('keydown', function (e) {
    if (lb.hidden) return;
    if (e.key === 'Escape') close();
    else if (e.key === '+' || e.key === '=') zoomAt(1.4, 0, 0);
    else if (e.key === '-') zoomAt(1 / 1.4, 0, 0);
    else if (e.key === '0') { s = 1; tx = 0; ty = 0; apply(); }
  });
  route();
})();
</script>`;

const nav = PAGES.map(p => `<a href="#${p.id}" data-page="${p.id}">${p.name}</a>`).join('');
const doc = `<!doctype html>
<html lang="zh-CN">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="color-scheme" content="light dark">
<title>${esc(h1.replace(/（.*$/, ''))}</title>
<style>
${css}
</style>
</head>
<body>
<header class="top">
  <a class="brand" href="#home"><span class="logo" aria-hidden="true"></span>${esc(h1.replace(/（.*$/, ''))}</a>
  <nav class="nav" aria-label="页面">${nav}</nav>
  <button class="theme" type="button" aria-label="切换深色 / 浅色"><span aria-hidden="true"></span></button>
</header>
<main>
${pagesHtml}
</main>
<footer class="foot">由 tools/build.js 从 README.md 生成 · ${stamp}</footer>
<div class="lb" id="lb" hidden role="dialog" aria-modal="true" aria-label="看大图">
  <div class="lb-bar"><span class="lb-cap"></span><span class="lb-tools"><button class="lb-out" type="button" aria-label="缩小">−</button><button class="lb-fit" type="button">适应</button><button class="lb-in" type="button" aria-label="放大">+</button><button class="lb-close" type="button" aria-label="关闭">✕</button></span></div>
  <div class="lb-stage"></div>
  <p class="lb-hint">滚轮缩放 · 拖动平移 · 双击放大 / 复原 · Esc 关闭</p>
</div>
${script}
</body>
</html>
`;
fs.mkdirSync(out, { recursive: true });
fs.writeFileSync(path.join(out, 'index.html'), doc);
console.log(layMsg);
console.log(schOk ? `schematic OK, ${chk.parts} parts / ${chk.nets} nets, BOM ${bom.length} refs` : 'schematic issues: ' + JSON.stringify(issues));
console.log('built site/index.html', PAGES.length + ' pages', (doc.length / 1024).toFixed(0) + ' KB');
