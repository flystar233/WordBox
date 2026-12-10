"use strict";

const D = WordBoxData;
const byId = id => document.getElementById(id);
const nfmt = new Intl.NumberFormat("zh-CN");
const dateFmt = new Intl.DateTimeFormat("zh-CN", { month: "numeric", day: "numeric" });
const timeFmt = new Intl.DateTimeFormat("zh-CN", { dateStyle: "medium", timeStyle: "short" });
const signed = n => nfmt.format(n);
const pageSize = 20;
const storage = openStorage();
const reducedMotion = matchMedia("(prefers-reduced-motion: reduce)");
const { demo, history: demoHistory } = createDemo();
let snapshot = demo, history = demoHistory, localState = null;
let bookTag = "", days = 30, bucket = null, page = 0, matchingWords = [];
let memberships = {};
let trendFrame = 0;
let displayedTrend = null;

function element(tag, text, className) {
  const node = document.createElement(tag);
  if (text !== undefined) node.textContent = text;
  if (className) node.className = className;
  return node;
}

function createDemo() {
  const clock = 400 * 3600 + 1800;
  const sets = [
    ["n5", "新日语能力考试 N5", false, "あさ=早晨 あめ=雨 いえ=家 いく=去 いぬ=狗 うみ=海 えき=车站 おちゃ=茶 かえる=回去 かさ=伞 がっこう=学校 きく=听 きょう=今天 くる=来 くるま=汽车 さかな=鱼 じかん=时间 そら=天空 たべる=吃 でんしゃ=电车 ともだち=朋友 なつ=夏天 にほん=日本 のむ=喝 はな=花 ひる=白天 ほん=书 みず=水 やま=山 よむ=读"],
    ["ox3000", "牛津 3000", true, "abandon=放弃 abroad=在国外 accept=接受 achieve=实现 advise=建议 afford=负担得起 apple=苹果 arrange=安排 attend=出席 avoid=避免 borrow=借用 cat=猫 change=变化 choice=选择 compare=比较 decide=决定 develop=发展 effort=努力 enjoy=享受 explain=解释 fresh=新鲜的 improve=改善 include=包括 learn=学习 notice=注意 offer=提供 prepare=准备 remember=记得 return=返回 school=学校 suggest=建议 travel=旅行 under=在下方 useful=有用的 welcome=欢迎 work=工作 write=写 youth=青年"],
    ["cet4", "大学英语四级", true, "ability=能力 absorb=吸收 academic=学术的 access=获取 advantage=优势 benefit=好处 challenge=挑战 complex=复杂的 concern=担忧 conclude=总结 consider=考虑 consume=消耗 context=语境 create=创造 deliver=递送 economy=经济 essential=必要的 evidence=证据 focus=集中 general=通用的 impact=影响 knowledge=知识 maintain=维持 measure=衡量 method=方法 resource=资源 respond=回应 travel=旅行"],
    ["n4", "新日语能力考试 N4", false, "あいさつ=问候 あんしん=安心 うけつけ=接待处 うつくしい=美丽 おくれる=迟到 おこなう=举行 おどろく=惊讶 かいぎ=会议 かならず=一定 きかい=机会 けいけん=经验 こしょう=故障 しっぱい=失败 じゅんび=准备 せつめい=说明 だいじ=重要 たしか=确实 ちゅうい=注意 てつだう=帮忙 べんり=方便 ほうほう=方法 れんしゅう=练习"],
    ["phrase", "常用英语短语", true, "at last=终于,in fact=事实上,in time=及时,on time=准时,take care=保重,by chance=偶然,look after=照顾,for example=例如,at least=至少,as usual=照常,come back=回来,give up=放弃".replaceAll(",", "|")]
  ];
  const words = [], idsByHead = new Map();
  for (const [tag, name, english, entries] of sets) {
    const ids = entries.split(tag === "phrase" ? "|" : " ").map(entry => {
      const [head, meaning] = entry.split("=");
      if (idsByHead.has(head)) return idsByHead.get(head);
      const id = words.length;
      const sample = (id * 37 + 17) % 113;
      const level = sample < 16 ? 0 : sample < 53 ? 1 + sample % 3 : 4 + sample % 5;
      const bucket = (id * 13) % 12;
      const due = level ? 400 + (bucket < 2 ? -bucket * 13 : (bucket - 1) * 14) : 0;
      const events = level ? Array.from({ length: 1 + id % 7 }, (_, i) => ({
        time: clock - (id % 23 + (id % 7 - i) * 26) * 3600,
        kind: (i + id) % 5 === 0 ? "忘了" : "记得或已熟跳过"
      })) : [];
      words.push({ head, meaning, level, due, events });
      idsByHead.set(head, id);
      return id;
    });
    idsByHead.set("book:" + tag, { tag, name, english, ids });
  }
  const date = new Date();
  const data = {
    format: "wordbox-stats-v1", key: "demo", stamp: date.toISOString(), hour: 400, clock,
    books: sets.map(([tag]) => idsByHead.get("book:" + tag)), words
  };
  const offsets = [29, 25, 22, 17, 14, 10, 7, 4, 2, 0];
  const points = offsets.map(offset => {
    const sample = words.map((word, id) => {
      const started = (id * 31 + 7) % 39 + 2;
      const mastered = Math.max(0, started - (id * 9 % 13 + 2));
      const level = offset > started ? 0 : offset > mastered && word.level >= 4 ? 3 : word.level;
      return { ...word, level };
    });
    return D.point({ ...data, stamp: new Date(date.getTime() - offset * D.day).toISOString(), words: sample });
  });
  return { demo: data, history: points };
}

function openStorage() {
  return new Promise(resolve => {
    if (!window.indexedDB) return resolve(null);
    const request = indexedDB.open("wordbox-local-stats", 1);
    request.onupgradeneeded = () => request.result.createObjectStore("data");
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => resolve(null);
  });
}

async function readLocal() {
  const db = await storage;
  if (!db) return null;
  return new Promise(resolve => {
    const request = db.transaction("data").objectStore("data").get("latest");
    request.onsuccess = () => resolve(request.result || null);
    request.onerror = () => resolve(null);
  });
}

async function writeLocal(value) {
  const db = await storage;
  if (!db) return false;
  return new Promise(resolve => {
    const transaction = db.transaction("data", "readwrite");
    transaction.objectStore("data").put(value, "latest");
    transaction.oncomplete = () => resolve(true);
    transaction.onerror = transaction.onabort = () => resolve(false);
  });
}

function setView(value, points) {
  snapshot = value;
  history = points;
  bookTag = "";
  bucket = null;
  page = 0;
  byId("search").value = "";
  byId("word-filter").value = "all";
  byId("save-backup").disabled = snapshot === demo;
  const selector = byId("book-select");
  selector.replaceChildren(new Option("全部词书", ""), ...snapshot.books.map(book => new Option(book.name, book.tag)));
  memberships = {};
  for (const book of value.books) {
    for (const id of new Set(book.ids)) {
      if (D.hasStudied(value.words[id])) (memberships[id] ??= []).push(book.name);
    }
  }
  byId("data-status").textContent = value === demo ? "演示数据 · 导入备份查看真实进度" : "同步或导入于 " + timeFmt.format(new Date(value.stamp));
  render();
}

async function ingest(value) {
  const next = D.learnedOnly(D.validate(value));
  D.carryHistory(localState?.snapshot, next);
  const archive = localState?.archive || {};
  const previous = Object.hasOwn(archive, next.key) ? archive[next.key] : [];
  const points = previous.filter(item => item.stamp !== next.stamp);
  points.push(D.point(next));
  points.sort((a, b) => Date.parse(a.stamp) - Date.parse(b.stamp));
  const normalized = points.slice(-180);
  localState = { snapshot: next, archive: { ...archive, [next.key]: normalized } };
  setView(next, normalized);
  if (!await writeLocal(localState)) {
    byId("data-status").textContent += " · 浏览器未保存快照";
  }
}

function render(animateCharts = false) {
  const hide = byId("hide-basic").checked;
  const ids = D.scope(snapshot, bookTag, hide);
  const stats = D.summaryFor(snapshot, bookTag, hide);
  for (const key of ["seen", "mastered", "due"]) byId(key).textContent = signed(stats[key]);
  byId("seen-note").textContent = "词书共 " + signed(stats.total) + " 词";
  renderTrend(animateCharts);
  renderReview(ids, animateCharts);
  renderBooks(hide);
  renderWords(ids);
}

function svg(tag, attributes, value) {
  const node = document.createElementNS("http://www.w3.org/2000/svg", tag);
  Object.entries(attributes).forEach(([key, val]) => node.setAttribute(key, val));
  if (value !== undefined) node.textContent = value;
  return node;
}

function chartPath(points) {
  return points.map(({ x, y }, i) => (i ? "L " : "M ") + x + " " + y).join(" ");
}

function chartHeight(points, x) {
  const next = points.findIndex(point => point.x >= x);
  if (next === 0) return points[0].y;
  if (next < 0) return points.at(-1).y;
  const before = points[next - 1], after = points[next];
  return before.y + (after.y - before.y) * (x - before.x) / (after.x - before.x);
}

function startOfDate(date, offset = 0) {
  return new Date(date.getFullYear(), date.getMonth(), date.getDate() + offset).getTime();
}

function alongSeries(points, position) {
  const first = points[0].x, last = points.at(-1).x;
  const x = first + (last - first) * position;
  return { x, y: chartHeight(points, x) };
}

function seriesPosition(points, x) {
  const span = points.at(-1).x - points[0].x;
  return span ? (x - points[0].x) / span : 0;
}

function renderTrend(animate = false) {
  const card = byId("trend-chart");
  cancelAnimationFrame(trendFrame);
  const previous = displayedTrend;
  displayedTrend = null;
  const key = bookTag ? "book:" + bookTag : "all";
  const filter = Number(byId("hide-basic").checked);
  const recorded = history.flatMap(point => {
    const date = Date.parse(point.stamp);
    const count = point.grouped[key]?.[filter];
    return count ? [{ ...count, date }] : [];
  });
  const now = new Date();
  const firstDate = recorded.length ? new Date(recorded[0].date) : now;
  const lastDate = recorded.length ? new Date(recorded.at(-1).date) : now;
  const domainStart = days ? startOfDate(now, 1 - days) : startOfDate(firstDate);
  const domainEnd = startOfDate(days ? now : lastDate, 1);
  const available = recorded.filter(point => point.date >= domainStart && point.date < domainEnd);
  const single = available.length === 1;
  const scopeName = snapshot.books.find(book => book.tag === bookTag)?.name || "全部词书";
  const description = [scopeName, signed(available.length) + " 次同步快照"];
  if (filter) description.push("已筛除基础词");
  if (available.length > 1 && available.every(point =>
    point.seen === available[0].seen && point.mastered === available[0].mastered)) description.push("学过和已掌握数量均未变");
  byId("trend-explanation").textContent = description.join(" · ");

  const width = Math.max(245, card.clientWidth), height = 205;
  const left = 36, right = width - 14, top = 17, bottom = 174;
  const maxValue = Math.max(...available.map(point => point.seen), 1);
  const magnitude = Math.pow(10, Math.floor(Math.log10(maxValue / 4)));
  const step = Math.max(1, Math.ceil(maxValue / 4 / magnitude) * magnitude);
  const x = date => left + (right - left) * (date - domainStart) / (domainEnd - domainStart);
  const y = value => bottom - value / (step * 4) * (bottom - top);
  const graph = svg("svg", { viewBox: [0, 0, width, height].join(" "), role: "img",
    "aria-label": "学过与已掌握词条的同步趋势" });
  const axes = svg("g", {});
  graph.append(axes);
  for (let i = 0; i <= 4; ++i) {
    const row = y(i * step);
    axes.append(svg("line", { x1: left, y1: row, x2: right, y2: row, class: "axis-grid" }));
    axes.append(svg("text", { x: left - 8, y: row + 4, "text-anchor": "end", class: "axis-label" }, signed(i * step)));
  }
  const dayCount = Math.round((domainEnd - domainStart) / D.day);
  const hourTicks = !days && dayCount === 1;
  const tickFormat = hourTicks
    ? new Intl.DateTimeFormat("zh-CN", { hour: "2-digit", minute: "2-digit", hour12: false })
    : dateFmt;
  const tickCount = Math.min(Math.max(2, Math.floor((right - left) / 73) + 1), hourTicks ? 5 : dayCount);
  for (let i = 0; i < tickCount; ++i) {
    const finalTick = i === tickCount - 1;
    const share = i / (tickCount - 1);
    const tick = hourTicks ? domainStart + (domainEnd - domainStart) * share
      : startOfDate(new Date(domainStart), Math.round((dayCount - 1) * share));
    const anchor = i === 0 ? "start" : finalTick ? "end" : "middle";
    axes.append(svg("text", { x: finalTick ? right : x(tick), y: 197, "text-anchor": anchor, class: "axis-label" },
      tickFormat.format(new Date(finalTick ? domainEnd - 1 : tick))));
  }
  if (!available.length) {
    card.replaceChildren(graph, element("p", "这个时间范围内没有同步快照。", "chart-empty"));
    return;
  }
  const series = ["seen", "mastered"].map(field => {
    const points = available.map(point => ({ x: x(point.date), y: y(point[field]) }));
    const area = !single && field === "seen" ? svg("path", { class: "chart-area" }) : null;
    const line = !single ? svg("path", { class: "chart-path " + field }) : null;
    if (!single) {
      if (area) graph.append(area);
      graph.append(line);
    }
    const dots = available.map((point, i) => {
      const dot = svg("circle", { cx: points[i].x, r: i === available.length - 1 ? 4.3 : 2.8, class: "chart-dot " + field });
      dot.append(svg("title", {}, timeFmt.format(new Date(point.date)) + " · " + (field === "seen" ? "学过 " : "已掌握 ") + signed(point[field])));
      graph.append(dot);
      return dot;
    });
    return { points, area, line, dots };
  });
  const draw = (entry, visible, dotPositions) => {
    if (entry.line) {
      const path = chartPath(visible);
      entry.line.setAttribute("d", path);
      entry.area?.setAttribute("d", path + " L " + visible.at(-1).x + " " + bottom + " H " + visible[0].x + " Z");
    }
    entry.dots.forEach((dot, i) => {
      dot.setAttribute("cx", dotPositions[i].x);
      dot.setAttribute("cy", dotPositions[i].y);
    });
  };
  const finalPoints = series.map(entry => entry.points);
  const canAnimate = animate && !reducedMotion.matches;
  const morph = canAnimate && !single && previous?.width === width && previous.points[0].length > 1;
  if (morph) {
    const transitions = series.map(({ points }, i) => {
      const source = previous.points[i];
      const positions = series => series.map(point => seriesPosition(series, point.x));
      const stops = [...new Set([...positions(source), ...positions(points)])].sort((a, b) => a - b);
      return {
        path: stops.map(position => ({ from: alongSeries(source, position), to: alongSeries(points, position) })),
        dots: points.map(point => ({ from: alongSeries(source, seriesPosition(points, point.x)), to: point }))
      };
    });
    const start = performance.now();
    function tick(now) {
      const progress = reducedMotion.matches ? 1 : Math.min(1, Math.max(0, (now - start) / 340));
      const ease = 1 - (1 - progress) ** 3;
      const positionAt = ({ from, to }) => ({
        x: from.x + (to.x - from.x) * ease,
        y: from.y + (to.y - from.y) * ease
      });
      const visible = series.map((entry, i) => {
        const transition = transitions[i];
        const points = progress === 1 ? entry.points : transition.path.map(positionAt);
        draw(entry, points, transition.dots.map(positionAt));
        return points;
      });
      displayedTrend = { width, points: visible };
      if (progress < 1) trendFrame = requestAnimationFrame(tick);
    }
    tick(start);
  } else {
    displayedTrend = { width, points: finalPoints };
    series.forEach(entry => draw(entry, entry.points, entry.points));
  }
  card.replaceChildren(graph);
  if (canAnimate) {
    const fade = morph ? axes : graph;
    fade.animate([{ opacity: morph ? .68 : .35 }, { opacity: 1 }], { duration: 240, easing: "ease-out" });
  }
}

function renderReview(ids, animate = false) {
  const counts = Array(8).fill(0);
  for (const id of ids) {
    const slot = D.reviewBucket(snapshot.words[id], snapshot.hour);
    if (slot >= 0 && slot < counts.length) ++counts[slot];
  }
  const limit = Math.max(1, ...counts);
  const chart = byId("review-chart");
  if (!chart.children.length) chart.replaceChildren(...counts.map((_, i) => {
    const label = i ? "+" + i + " 天" : "已到期";
    const button = element("button", undefined, "review-day");
    button.type = "button";
    const bar = element("span", undefined, "bar-area");
    bar.append(element("strong"), element("i"));
    button.append(bar, element("span", label, "bar-label"));
    button.onclick = () => selectBucket(i);
    return button;
  }));
  const columns = [...chart.children].map(button => ({
    button, number: button.querySelector("strong"), fill: button.querySelector("i")
  }));
  const canAnimate = animate && !reducedMotion.matches;
  const before = canAnimate ? columns.map(({ fill }) => fill.getBoundingClientRect().height) : [];
  columns.forEach(({ button, number, fill }, i) => {
    const value = counts[i];
    const title = i ? "未来第 " + i + " 个 24 小时区间" : "已到期";
    button.setAttribute("aria-label", title + "，" + value + " 词");
    button.setAttribute("aria-pressed", String(bucket === i));
    button.title = title + " · " + value + " 词";
    for (const part of [fill, number]) part.getAnimations().forEach(animation => animation.cancel());
    fill.style.height = (value ? 9 + 78 * value / limit : 2) + "%";
    number.textContent = String(value);
  });
  if (canAnimate) {
    const after = columns.map(({ fill }) => fill.getBoundingClientRect().height);
    const timing = { duration: 340, easing: "cubic-bezier(.2,.65,.3,1)" };
    columns.forEach(({ number, fill }, i) => {
      const delta = after[i] - before[i];
      if (Math.abs(delta) < .5 || !after[i]) return;
      fill.animate([{ transform: "scaleY(" + before[i] / after[i] + ")" }, { transform: "scaleY(1)" }], timing);
      number.animate([{ transform: "translateY(" + delta + "px)" }, { transform: "translateY(0)" }], timing);
    });
  }
}

function renderBooks(hide) {
  const rows = snapshot.books.map(book => {
    const stats = D.summaryFor(snapshot, book.tag, hide);
    const row = element("tr");
    if (book.tag === bookTag) row.className = "selected-book";
    const name = element("td");
    const link = element("button", book.name, "book-link");
    link.type = "button";
    link.onclick = () => {
      byId("book-select").value = book.tag;
      setBook(book.tag);
      byId("words").scrollIntoView();
    };
    name.append(link);
    const progress = element("td");
    const track = element("div", undefined, "track");
    track.setAttribute("role", "img");
    track.setAttribute("aria-label", "已掌握 " + stats.mastered + "，学习中 " + (stats.seen - stats.mastered) + "，其余词 " + (stats.total - stats.seen));
    for (const [count, state] of [[stats.mastered, "mastered"], [stats.seen - stats.mastered, "learning"]]) {
      const mark = element("i", undefined, state);
      mark.style.width = (stats.total ? 100 * count / stats.total : 0) + "%";
      track.append(mark);
    }
    progress.append(track);
    row.append(name, progress, element("td", signed(stats.mastered) + " / " + signed(stats.total), "number"),
      element("td", signed(stats.due), stats.due ? "number has-due" : "number"));
    return row;
  });
  byId("book-rows").replaceChildren(...rows);
}

function learningStatus(level) {
  if (level === 0) return "未学";
  if (level === 1) return "待巩固";
  if (level <= 3) return "巩固中";
  if (level <= 5) return "已掌握";
  return "已熟练";
}

function reviewInterval(level) {
  if (level === 0) return "未排期";
  if (level === 1) return "按重练排期";
  return D.interval[level] + "天后";
}

function dueLabel(word) {
  if (!word.level) return "未排期";
  const hours = word.due - snapshot.hour;
  return hours <= 0 ? "已到期" : hours < 24 ? hours + " 小时后" : Math.ceil(hours / 24) + " 天内";
}

function learnedTime(event) {
  if (!event) return "暂无记录";
  if (event.unix) return timeFmt.format(new Date(event.unix * 1000));
  const seconds = Math.max(0, (snapshot.clock ?? snapshot.hour * 3600) - event.time);
  const minutes = Math.floor(seconds / 60);
  if (!minutes) return "快照时刻";
  if (minutes < 60) return minutes + " 分钟前";
  const hours = Math.floor(minutes / 60);
  if (hours < 24) return hours + " 小时前";
  return Math.floor(hours / 24) + " 天前";
}

function showHistory(word) {
  const events = word.events;
  byId("history-title").textContent = word.head;
  byId("history-summary").textContent = "已记录 " + signed(events.length) + " 次学习";
  byId("history-rows").replaceChildren(...events.slice().reverse().map(event => {
    const row = element("tr");
    row.append(element("td", learnedTime(event)), element("td", event.kind));
    return row;
  }));
  byId("history-dialog").showModal();
}

function renderWords(ids = D.scope(snapshot, bookTag, byId("hide-basic").checked)) {
  const query = byId("search").value.trim().toLocaleLowerCase();
  const filter = byId("word-filter").value;
  matchingWords = ids.filter(id => {
    const word = snapshot.words[id];
    if (!D.hasStudied(word)) return false;
    const due = D.reviewBucket(word, snapshot.hour);
    if (bucket !== null && bucket !== due) return false;
    if (filter === "due" && due !== 0) return false;
    if (filter === "learning" && (!word.level || word.level >= 4)) return false;
    if (filter === "mastered" && word.level < 4) return false;
    return !query || word.head.toLocaleLowerCase().includes(query) || word.meaning.toLocaleLowerCase().includes(query);
  });
  matchingWords.sort((a, b) => {
    const x = snapshot.words[a], y = snapshot.words[b];
    return Boolean(y.level) - Boolean(x.level) || x.due - y.due || x.head.localeCompare(y.head);
  });
  const pages = Math.max(1, Math.ceil(matchingWords.length / pageSize));
  page = Math.min(page, pages - 1);
  const rows = matchingWords.slice(page * pageSize, (page + 1) * pageSize).map(id => {
    const word = snapshot.words[id];
    const row = element("tr");
    const level = element("td", undefined, "learning-status");
    const style = word.level === 0 ? "tag unlearned" : word.level >= 4 ? "tag mastered" : "tag";
    level.append(element("span", learningStatus(word.level), style));
    const events = word.events ?? [];
    const count = element("td", events.length ? undefined : "暂无记录", "recent-study");
    if (events.length) {
      const history = element("button", signed(events.length) + " 次", "book-link");
      history.type = "button";
      history.setAttribute("aria-label", "查看 " + word.head + " 的 " + events.length + " 次学习记录");
      history.onclick = () => showHistory(word);
      count.append(history);
    }
    row.append(element("td", word.head, "number"), element("td", word.meaning || "暂无释义"),
      element("td", memberships[id]?.join("、") || "未收录"), level,
      count, element("td", learnedTime(events.at(-1)), "recent-study"),
      element("td", reviewInterval(word.level), "review-interval"),
      element("td", dueLabel(word), word.level && word.due <= snapshot.hour ? "has-due" : ""));
    return row;
  });
  if (!rows.length) {
    const anyHistory = Object.values(snapshot.words).some(D.hasStudied);
    const empty = element("td", anyHistory ? "没有符合当前条件的词条。" : "还没有学习记录。在词匣完成评分后再同步。");
    empty.colSpan = 8;
    rows.push(element("tr"));
    rows[0].append(empty);
  }
  byId("word-rows").replaceChildren(...rows);
  byId("word-count").textContent = "共 " + signed(matchingWords.length) + " 词";
  byId("page-number").textContent = (page + 1) + " / " + pages;
  byId("prev").disabled = page === 0;
  byId("next").disabled = page >= pages - 1;
  byId("export-button").disabled = !matchingWords.length;
  const clear = byId("clear-bucket");
  clear.hidden = bucket === null;
  clear.textContent = bucket === 0 ? "清除已到期筛选" : "清除 +" + bucket + " 天筛选";
}

function setBook(tag) {
  bookTag = tag;
  bucket = null;
  page = 0;
  byId("word-filter").value = "all";
  render(true);
}

function selectBucket(value) {
  bucket = value;
  page = 0;
  byId("search").value = "";
  byId("word-filter").value = "all";
  render();
  byId("words").scrollIntoView();
}

function download(filename, body, type) {
  const url = URL.createObjectURL(new Blob([body], { type }));
  const a = element("a");
  a.href = url;
  a.download = filename;
  a.click();
  setTimeout(() => URL.revokeObjectURL(url), 1000);
}

function csv(value) {
  const content = String(value);
  const escaped = /^(?:\s*[=+\-@]|[\t\r\n])/.test(content) ? "'" + content : content;
  return '"' + escaped.replaceAll('"', '""') + '"';
}

async function importFiles(files) {
  const feedback = byId("import-feedback");
  feedback.textContent = "正在校验备份…";
  try {
    const list = [...files];
    if (list.length === 1 && list[0].name.toLowerCase().endsWith(".json")) {
      if (list[0].size > 12 * 1024 * 1024) throw new Error("快照文件超过 12 MiB。");
      await ingest(JSON.parse(await list[0].text()));
    } else {
      if ((list.length !== 3 && list.length !== 4) || list.some(file => file.size > 2 * 1024 * 1024)) {
        throw new Error("请选择同一份备份中的学习记录、词典和词书目录。");
      }
      const files = await Promise.all(list.map(file => file.arrayBuffer()));
      const magic = f => f.byteLength >= 4 ? new DataView(f).getUint32(0, true) : 0;
      const dict = files.find(f => magic(f) === 0x54444357);
      const books = files.find(f => magic(f) === 0x424b4357);
      const study = files.find(f => f !== dict && f !== books && f.byteLength === 0x20000);
      const historyFile = files.find(f => f !== dict && f !== books && f !== study && f.byteLength === 0x17000);
      if (!study || !dict || !books) throw new Error("没有找到匹配的词典和词书目录。");
      if (list.length === 4 && !historyFile) throw new Error("评分历史备份长度无效。");
      await ingest(D.parse(study, dict, books, historyFile));
    }
    byId("import-dialog").close();
  } catch (error) {
    feedback.textContent = "导入失败。 " + error.message;
  } finally {
    byId("file-input").value = "";
  }
}

const dialog = byId("import-dialog");
byId("import-button").onclick = () => {
  byId("import-feedback").textContent = "";
  dialog.showModal();
};
byId("file-input").onchange = event => {
  if (event.target.files.length) void importFiles(event.target.files);
};
const drop = byId("drop-zone");
drop.ondragover = event => { event.preventDefault(); drop.classList.add("drag"); };
drop.ondragleave = () => drop.classList.remove("drag");
drop.ondrop = event => { event.preventDefault(); drop.classList.remove("drag"); void importFiles(event.dataTransfer.files); };
byId("save-backup").onclick = () => download("wordbox-study.json", JSON.stringify(snapshot), "application/json");
byId("demo-button").onclick = () => { setView(demo, demoHistory); dialog.close(); };
byId("book-select").onchange = event => setBook(event.target.value);
byId("hide-basic").onchange = () => { page = 0; render(true); };
byId("periods").onclick = event => {
  const selected = event.target.closest("[data-days]");
  if (!selected) return;
  const nextDays = Number(selected.dataset.days);
  if (days === nextDays) return;
  days = nextDays;
  for (const button of byId("periods").children) button.setAttribute("aria-pressed", String(button === selected));
  renderTrend(true);
};
byId("view-due").onclick = () => selectBucket(0);
byId("clear-bucket").onclick = () => { bucket = null; page = 0; render(); };
byId("word-filter").onchange = () => { bucket = null; page = 0; render(); };
byId("search").oninput = () => { page = 0; renderWords(); };
byId("prev").onclick = () => { --page; renderWords(); };
byId("next").onclick = () => { ++page; renderWords(); };
byId("export-button").onclick = () => {
  const rows = matchingWords.map(id => {
    const word = snapshot.words[id];
    const events = word.events ?? [];
    return [word.head, word.meaning, memberships[id]?.join("、") || "", learningStatus(word.level),
      events.length || "", learnedTime(events.at(-1)), reviewInterval(word.level), dueLabel(word)].map(csv).join(",");
  });
  download("wordbox-study.csv", "\uFEFF" + ["词条,释义,词书,学习状态,学习次数,上次学习,复习时间,下次到期", ...rows].join("\r\n"), "text/csv;charset=utf-8");
};

function updateNavigation() {
  const hash = location.hash || "#overview";
  for (const link of document.querySelectorAll(".site-header nav a")) {
    if (link.hash === hash) link.setAttribute("aria-current", "location");
    else link.removeAttribute("aria-current");
  }
}
window.addEventListener("hashchange", updateNavigation);
updateNavigation();
let chartWidth;
new ResizeObserver(([entry]) => {
  const width = entry.contentRect.width;
  if (chartWidth === width) return;
  chartWidth = width;
  renderTrend();
}).observe(byId("trend-chart"));
setView(demo, demoHistory);
void readLocal().then(value => {
  if (!value || localState) return;
  try {
    const latest = D.learnedOnly(D.validate(value.snapshot));
    localState = { ...value, snapshot: latest };
    setView(latest, value.archive[latest.key] || [D.point(latest)]);
    if (latest !== value.snapshot) void writeLocal(localState);
  } catch {
    // An obsolete local record should never prevent opening the dashboard.
  }
});

if (typeof WordBoxSerial !== "undefined") {
  const button = byId("device-button");
  button.hidden = false;
  button.onclick = async () => {
    const status = byId("data-status");
    const previousStatus = status.textContent;
    button.disabled = true;
    try {
      status.textContent = "请在浏览器弹出的窗口中选择词匣串口…";
      const port = await WordBoxSerial.requestPort();
      const onStatus = message => { status.textContent = message; };
      const { snapshot: value, resetFailed } = await WordBoxSerial.readDevice(port, onStatus);
      await ingest(value);
      if (resetFailed) status.textContent += " · 可按设备复位键恢复学习";
    } catch (error) {
      status.textContent = error.name === "NotFoundError" ? previousStatus : "读取失败。 " + error.message;
    } finally {
      button.disabled = false;
    }
  };
} else if (location.protocol === "http:" && ["127.0.0.1", "localhost"].includes(location.hostname)) {
  const deviceConfig = async () => {
    const response = await fetch("/api/wordbox");
    if (!response.ok || !(response.headers.get("content-type") || "").startsWith("application/json")) {
      throw new Error("未连接到词匣读取服务。");
    }
    return response.json();
  };
  void deviceConfig().then(config => {
    if (!config.port || !config.token) return;
    const button = byId("device-button");
    button.hidden = false;
    button.title = "读取 " + config.port + " 上的词匣";
    button.onclick = async () => {
      button.disabled = true;
      try {
        const current = await deviceConfig();
        if (!current.port || !current.token) throw new Error("读取服务没有配置串口。");
        byId("data-status").textContent = "正在读取 " + current.port + "，设备会短暂重启…";
        const response = await fetch("/api/sync", { method: "POST", headers: { "X-WordBox-Token": current.token } });
        const value = await response.json();
        if (!response.ok) throw new Error(value.error);
        await ingest(value);
      } catch (error) {
        byId("data-status").textContent = "读取失败。 " + error.message;
      } finally {
        button.disabled = false;
      }
    };
  }).catch(() => {});
}
