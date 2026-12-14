"use strict";

const $ = (id) => document.getElementById(id);
const data = JSON.parse($("portal-data").textContent);
const matchIds = new Set(data.matches.map((match) => match.id));
const matchesById = new Map(data.matches.map((match) => [match.id, match]));
const bots = new Map();
const botSelect = $("bot");
const methodSelect = $("method");
const queryInput = $("query");
const trackLinks = [...$("tracks").querySelectorAll("[data-track]")];
const search = new URLSearchParams(window.location.search);

const states = {
  queued: "排队中",
  checking: "体检中",
  evaluating: "评测中",
  completed: "已完成",
  failed: "失败",
  bot_fault: "BOT 故障",
  duplicate: "重复版本",
};
const compileStates = {
  compile_error: "编译失败",
  compile_timeout: "编译超时",
  illegal_include: "非法头文件",
  compile_out_of_memory: "编译内存超限",
  compile_output_limit: "编译输出超限",
};
const operationLabels = {
  withdrawal: "撤榜",
  reinstatement: "恢复成绩",
  retest: "复测",
  appeal: "申诉",
  referee_change: "裁判修订",
};
const deckArchetypes = {
  p01: "攻城槌樵夫", p02: "石人暗夜女巫", p03: "速转野猪", p04: "女武神飞桶",
  p05: "巨人墓园", p06: "天狗气球", p07: "蝙蝠苍蝇巨人", p08: "地震四猪",
  p09: "卫队四猪", p10: "迫击炮骷髅桶", p11: "熔炉墓园", p12: "速转连弩",
  p13: "大电皮卡羊", p14: "地震野猪", p15: "毒药钻机", p16: "毒药矿炸",
  p17: "皇家巨人", p18: "电龙石头人", p19: "绿胖电车", p20: "大电雷巨",
  p21: "超骑王子小王子", p22: "地狱塔火箭飞桶", p23: "蓝胖樵夫气球冰冻", p24: "水人天使武僧",
};

function node(tag, text) {
  const element = document.createElement(tag);
  if (text !== undefined) element.textContent = text;
  return element;
}

function link(url, label) {
  const element = node("a", label);
  element.href = url;
  return element;
}

function table(parent, columns, rows, cellClasses = null) {
  if (!rows.length) {
    const empty = node("p", "暂无符合条件的记录。");
    empty.className = "empty";
    parent.append(empty);
    return;
  }
  const grid = node("table");
  const header = grid.createTHead().insertRow();
  for (const title of columns) {
    const heading = node("th", title);
    heading.scope = "col";
    header.append(heading);
  }
  const body = grid.createTBody();
  rows.forEach((cells, rowIndex) => {
    const row = body.insertRow();
    cells.forEach((value, colIndex) => {
      const td = row.insertCell();
      const cls = cellClasses?.[rowIndex]?.[colIndex];
      if (cls) td.className = cls;
      td.append(value ?? "—");
    });
  });
  parent.append(grid);
}

function appendOption(select, value, label) {
  const option = node("option", label);
  option.value = value;
  select.append(option);
}

function noteBot(bot) {
  if (bot.id) bots.set(bot.id, { ...bots.get(bot.id), ...bot });
}

function botName(bot) {
  return bot.name || bot.slug || bot.author || "未命名";
}

function botLabel(id) {
  const bot = bots.get(id);
  return bot.slug ? `${botName(bot)} (${bot.slug})` : botName(bot);
}

function versionTrack(version) {
  return ["code", "model"].includes(version.track) ? version.track : "legacy";
}

function chooseTrack() {
  const tracks = trackLinks.map((item) => item.dataset.track);
  const requested = search.get("track");
  if (tracks.includes(requested)) return requested;
  const version = search.get("version")?.toLowerCase();
  if (version) {
    const found = data.versions.find((bot) => bot.commit === version || bot.sha256 === version);
    if (found) return versionTrack(found);
    const match = data.matches.find((item) =>
      item.id === version ||
      item.bots.some((bot) => bot.commit === version || bot.sha256 === version),
    );
    if (match) return match.track;
  }
  return "all";
}

const track = chooseTrack();
const trackMatches = data.matches.filter((match) => track === "all" || match.track === track);
const trackVersions = data.versions.filter((bot) => track === "all" || versionTrack(bot) === track);

function botButton(bot) {
  if (!bot.id) return botName(bot);
  if (!bots.has(bot.id)) {
    return link("?track=all&bot=" + encodeURIComponent(bot.id) + "#profile", botName(bot));
  }
  const button = node("button", botName(bot));
  button.type = "button";
  button.addEventListener("click", () => {
    queryInput.value = methodSelect.value = "";
    botSelect.value = bot.id;
    render();
    $("profile-title").focus();
  });
  return button;
}

function shaLink(value) {
  if (!value) return "—";
  const url = new URL(window.location.href);
  url.searchParams.set("track", track);
  url.searchParams.set("version", value);
  url.hash = "archives";
  const result = link(url, value);
  result.title = value;
  return result;
}

function receiptLink(id, label = "回执") {
  return matchIds.has(id) ? link(`receipts/${id}.json`, label) : "—";
}

function methodKey(method) {
  return method ? `m:${method}` : "unknown";
}

function botPasses(bot, query, matchId = "") {
  if (botSelect.value && bot.id !== botSelect.value) return false;
  if (methodSelect.value && methodKey(bot.method) !== methodSelect.value) return false;
  return !query || [
    bot.name, bot.slug, bot.author, bot.commit, bot.sha256,
    bot.pr ? `#${bot.pr}` : "", matchId,
  ].some((value) => String(value ?? "").toLowerCase().includes(query));
}

function isScored(match) {
  return (match.status === "completed" || (match.status === "bot_fault" && match.competition)) &&
    !match.withdrawn;
}

function addOutcome(counts, key, match, seat) {
  const total = counts.get(key) || [0, 0, 0];
  const outcome = match.winner === null ? 2 : Number(match.winner !== seat);
  total[outcome]++;
  counts.set(key, total);
}

function totals(values) {
  return values ? values.join(" ／ ") : "—";
}

function compareVersions(a, b) {
  return (a.updated_at || 0) - (b.updated_at || 0) || (a.pr || 0) - (b.pr || 0);
}

function matchState(match) {
  if (match.withdrawn) return "已撤榜";
  return compileStates[match.fault] || states[match.status] || match.status;
}

function renderVersions(versions) {
  const rows = [];
  const newest = [...versions].sort(compareVersions).reverse();
  for (const version of newest) {
    const pr = version.pr
      ? link(`https://github.com/Sterling-Wong/CR-online-benchmark/pull/${version.pr}`, `#${version.pr}`)
      : version.event_entrant ? "S1 横评" : "—";
    const match = matchesById.get(version.match_id);
    const stage = { preview: "标准档已完成", merged: "完整档已归档", opening: "横评已归档" }[version.stage];
    const state = stage || compileStates[match?.fault] || states[version.status] || version.status;
    rows.push([
      pr,
      botButton(version),
      version.slug || version.event_entrant || "—",
      version.method || "未记录",
      shaLink(version.commit),
      match?.withdrawn ? `${state} · 已撤榜` : state,
      receiptLink(version.match_id),
    ]);
  }
  const parent = $("versions");
  parent.replaceChildren();
  table(parent, ["PR", "BOT", "投稿目录", "开发方式", "提交版本", "状态", "场次"], rows);
}

function renderProfile(versions, matches, query) {
  const id = botSelect.value;
  $("profile").hidden = !id;
  if (!id) return;
  const title = $("profile-title");
  title.tabIndex = -1;
  title.textContent = botLabel(id);

  const selected = [...versions].sort(compareVersions).at(-1) || bots.get(id);
  $("profile-description").textContent = selected?.description || "";
  $("profile-description").hidden = !selected?.description;
  renderNotes(selected?.notes || "");
  $("profile-notes").hidden = !selected?.notes;
  renderCompetitionProfile(id, query);

  const versionCounts = new Map();
  const deckCounts = new Map();
  const cards = new Map();
  const opponentCounts = new Map();
  const history = new Map();
  for (const version of [...versions].sort(compareVersions).reverse()) {
    history.set(version.commit || version.sha256, version);
  }
  for (const match of matches) {
    match.bots.forEach((bot, seat) => {
      if (!botPasses(bot, query, match.id)) return;
      const version = bot.commit || bot.sha256;
      if (!history.has(version)) history.set(version, bot);
      if (!isScored(match)) return;
      const deck = match.decks[seat];
      const deckKey = deck.version || deck.id;
      cards.set(deckKey, deck);
      addOutcome(versionCounts, version, match, seat);
      addOutcome(deckCounts, deckKey, match, seat);
      addOutcome(opponentCounts, match.bots[1 - seat].id, match, seat);
    });
  }
  const historySection = $("profile-version");
  historySection.replaceChildren(node("h3", "版本历史"));
  table(historySection, ["提交版本", "内容摘要", "开发方式", "胜／负／平"], [...history].map(
    ([key, version]) => [
      shaLink(version.commit),
      shaLink(version.sha256),
      version.method || "未记录",
      totals(versionCounts.get(key)),
    ],
  ));
  const deckSection = $("profile-decks");
  deckSection.replaceChildren(node("h3", "卡组战绩"));
  table(deckSection, ["卡组", "胜／负／平"], [...deckCounts].map(([key, count]) => {
    const deck = cards.get(key);
    const details = node("details");
    details.append(node("summary", deckLabel(deck)), node("p", deck.cards.join(" · ") || "历史回执未记录卡牌"));
    if (deck.version && deck.version !== deck.id) details.append(node("code", deck.version));
    return [details, totals(count)];
  }));
  const opponentSection = $("profile-opponents");
  opponentSection.replaceChildren(node("h3", "对手战绩"));
  table(opponentSection, ["对手", "胜／负／平"], [...opponentCounts].map(
    ([opponent, count]) => [botButton(bots.get(opponent)), totals(count)],
  ));
}

function renderMatrix(matches) {
  const participants = new Map();
  for (const match of matches.filter(isScored)) {
    match.bots.forEach((bot, seat) => {
      if (!participants.has(bot.id)) participants.set(bot.id, new Map());
      addOutcome(participants.get(bot.id), match.bots[1 - seat].id, match, seat);
    });
  }
  const ordered = [...participants.keys()].sort((a, b) => botLabel(a).localeCompare(botLabel(b)));
  const parent = $("matrix");
  parent.replaceChildren();
  const rows = [];
  const classes = [];
  for (const id of ordered) {
    const row = [botButton(bots.get(id))];
    const rowCls = [""];
    for (const opponent of ordered) {
      const record = participants.get(id).get(opponent);
      row.push(totals(record));
      if (!record) rowCls.push("");
      else if (record[0] > record[1]) rowCls.push("cell-win");
      else if (record[0] < record[1]) rowCls.push("cell-loss");
      else rowCls.push("cell-even");
    }
    rows.push(row);
    classes.push(rowCls);
  }
  table(parent, ["BOT", ...ordered.map(botLabel)], rows, classes);
}

function hasReplay(match) {
  return !match.withdrawn && /^replays\/[0-9a-f]{64}\.json\.gz$/.test(match.replay);
}

function openReplay(match) {
  const url = "viewer.html?replay=" + encodeURIComponent(match.replay);
  $("replay-frame").src = url;
  $("replay-open").href = url;
  $("replay-title").textContent = match.bots.map(botName).join("  vs  ");
  $("replay-panel").showModal();
}

function replayButton(match, label = "▶ 观看回放") {
  if (!hasReplay(match)) return "—";
  const button = node("button", label);
  button.className = "play";
  button.type = "button";
  button.addEventListener("click", () => openReplay(match));
  return button;
}

function renderMatches(matches) {
  const parent = $("matches");
  parent.replaceChildren();
  const pageSize = 50;
  const totalPages = Math.ceil(matches.length / pageSize);
  const page = Math.max(0, Math.min(Number(parent.dataset.page) || 0, totalPages - 1));
  const rows = matches.slice(page * pageSize, (page + 1) * pageSize).map((match) => {
    let winner = "—";
    if (isScored(match)) {
      winner = match.winner === null
        ? badge("平局", "official")
        : badge(match.winner === 0 ? "A 席胜" : "B 席胜", match.winner === 0 ? "seat-a" : "seat-b");
    }
    return [
      receiptLink(match.id, match.id.slice(0, 12)),
      botButton(match.bots[0]),
      deckLabel(match.decks[0]),
      botButton(match.bots[1]),
      deckLabel(match.decks[1]),
      matchState(match),
      winner,
      replayButton(match, "▶ 播放"),
    ];
  });
  table(parent, ["场次回执", "A 席", "A 席卡组", "B 席", "B 席卡组", "状态", "胜方", "回放"], rows);
  if (totalPages > 1) {
    const nav = node("nav");
    nav.className = "more";
    nav.setAttribute("aria-label", "对局分页");
    for (const [label, target] of [["上一页", page - 1], ["下一页", page + 1]]) {
      const button = node("button", label);
      button.disabled = target < 0 || target >= totalPages;
      button.onclick = () => { parent.dataset.page = target; renderMatches(matches); };
      nav.append(button);
    }
    nav.append(node("span", (page + 1) + " / " + totalPages));
    parent.append(nav);
  }
}

function renderOperations() {
  const rows = [...data.operations].reverse().map((record) => {
    const targetLinks = node("div");
    for (const id of record.matches || []) {
      targetLinks.append(receiptLink(id, id.slice(0, 12)), " ");
    }
    return [
      record.id,
      record.date,
      operationLabels[record.kind],
      record.summary,
      record.reference?.startsWith("https://github.com/") ? link(record.reference, "查看依据 ↗") : record.reference,
      targetLinks,
    ];
  });
  table($("operations"), ["记录", "日期", "类型", "说明", "公开依据", "场次"], rows);
}

function render() {
  const query = queryInput.value.trim().toLowerCase();
  const versions = trackVersions.filter((job) => botPasses(job, query));
  const matches = trackMatches.filter((match) =>
    match.bots.some((bot) => botPasses(bot, query, match.id)),
  );
  renderProfile(versions, matches, query);
  renderVersions(versions);
  renderMatrix(matches);
  const visible = $("replays-only").checked ? matches.filter(hasReplay) : matches;
  $("match-summary").textContent = "共 " + matches.length + " 场对局 · " + matches.filter(hasReplay).length + " 场公开回放";
  $("matches").dataset.page = 0;
  renderMatches(visible);
}

document.title = `${data.title} · CR Online Benchmark`;
const currentSeason = data.season === "s1-preview" ? "s1" : "s2";
const rootPrefix = currentSeason === "s1" ? "" : "../";
const seasonLocation = (season) => (season === currentSeason ? "index.html" :
  season === "s2" ? "s2-deckbuild/index.html" : "../index.html");

$("download-board").href = rootPrefix + "LEADERBOARD.md";
$("home").href = seasonLocation("s1");
$("finals-nav").href = rootPrefix + "finals/index.html";
document.querySelectorAll('footer a[href="finals/index.html"]').forEach((el) => {
  el.href = rootPrefix + "finals/index.html";
});
document.querySelectorAll('footer a[href="LEADERBOARD.md"]').forEach((el) => {
  el.href = rootPrefix + "LEADERBOARD.md";
});
document.querySelectorAll('[data-season-card="s1"]').forEach((el) => {
  el.href = seasonLocation("s1") + "?board=s1#rankings";
  el.classList.toggle("active-season", currentSeason === "s1");
});
document.querySelectorAll('[data-season-card="s2"]').forEach((el) => {
  el.href = seasonLocation("s2") + "?board=s2#rankings";
  el.classList.toggle("active-season", currentSeason === "s2");
});

$("match-count").textContent = data.matches.length.toLocaleString();
$("entrant-count").textContent = (data.leaderboard[currentSeason] || []).length.toLocaleString();
$("anchor-count").textContent = (data.benchmarks?.[currentSeason] || []).length.toLocaleString();

if (currentSeason === "s2") {
  $("nav-season-pill").textContent = "S2 档案";
  $("nav-season-pill").classList.add("is-archived");
  $("season-badge").textContent = "S2 · 暂未开放";
  $("season-badge").className = "archived";
  $("entrant-legend").textContent = "归档选手";
  $("hero-title").textContent = "S2 决斗档案";
  $("lede").textContent = "以下为历史验收对局，仅供查阅。当前总榜 100% 采用 S1 固定卡组正式成绩。";
  $("entrant-label").textContent = "归档选手";
  $("promo-kicker").textContent = "历史档案 · S2 决斗构筑预览";
  $("promo-title").textContent = "S2 决斗构筑暂未开放线上投稿，欢迎参加 S1 固定卡组正式排位";
  $("promo-desc").textContent = "当前 S1 固定卡组赛正在进行中，总榜 100% 采信 S1 成绩；S2 构筑规则仍可在本地环境预览试跑。";
}

for (const item of $("seasons").querySelectorAll("[data-season]")) {
  item.href = seasonLocation(item.dataset.season) + "?board=" + item.dataset.season + "#archives";
  if (item.dataset.season === currentSeason) item.setAttribute("aria-current", "page");
}
for (const item of trackLinks) {
  item.hash = "archives";
  if (item.dataset.track === track) item.setAttribute("aria-current", "page");
}
$("versions-section").hidden = track === "cross";
for (const match of trackMatches) match.bots.forEach(noteBot);
[...trackVersions].sort(compareVersions).forEach(noteBot);
for (const id of [...bots.keys()].sort((a, b) => botLabel(a).localeCompare(botLabel(b)))) {
  appendOption(botSelect, id, botLabel(id));
}
const entries = [...trackVersions, ...trackMatches.flatMap((match) => match.bots)];
const methods = new Map(entries.map((bot) => [methodKey(bot.method), bot.method || "未记录"]));
for (const [key, value] of methods) appendOption(methodSelect, key, value);
queryInput.value = search.get("version") || "";
const profileBot = search.get("bot");
if (profileBot && bots.has(profileBot)) botSelect.value = profileBot;

$("replay-close").onclick = () => $("replay-panel").close();
$("replay-panel").addEventListener("close", () => $("replay-frame").removeAttribute("src"));
$("clear-bot").onclick = () => {
  botSelect.value = queryInput.value = "";
  render();
  botSelect.focus();
};
$("replays-only").checked = search.get("replays") === "1";
for (const control of [botSelect, methodSelect, queryInput, $("replays-only")]) {
  control.addEventListener("input", render);
}
render();
renderOperations();

function percent(value) {
  return value == null ? "—" : (value * 100).toFixed(1) + "%";
}

function profileLink(row, board) {
  const season = board === "s2" ? "s2" : "s1";
  const version = row.version;
  const params = new URLSearchParams({ board, track: "all", bot: row.id });
  if (version.commit || version.sha256) params.set("version", version.commit || version.sha256);
  return link(seasonLocation(season) + "?" + params + "#profile", botName(version));
}

function badge(text, kind = "") {
  const el = node("span", text);
  el.className = "badge" + (kind ? " " + kind : "");
  return el;
}

function renderNotes(source) {
  const content = $("notes-text");
  content.replaceChildren();
  let list, code;
  function appendText(parent, line) {
    for (const token of line.split(/(\*\*[^*]+\*\*|`[^`]+`|\[[^\]\n]+\]\(https?:\/\/[^\s)]+\))/g)) {
      if (token.startsWith("**") && token.endsWith("**")) parent.append(node("strong", token.slice(2, -2)));
      else if (token.startsWith("`") && token.endsWith("`")) parent.append(node("code", token.slice(1, -1)));
      else {
        const target = /^\[([^\]]+)\]\((https?:\/\/[^\s)]+)\)$/.exec(token);
        if (target) {
          try {
            parent.append(link(new URL(target[2]), target[1]));
          } catch {
            parent.append(token);
          }
        } else parent.append(token);
      }
    }
  }
  for (const line of source.split(/\r?\n/)) {
    if (line.startsWith("```")) {
      list = null;
      if (code) code = null;
      else {
        code = node("pre");
        content.append(code);
      }
    } else if (code) code.append(line + "\n");
    else if (/^[-*] /.test(line)) {
      if (!list) {
        list = node("ul");
        content.append(list);
      }
      const li = node("li");
      appendText(li, line.slice(2));
      list.append(li);
    } else {
      list = null;
      if (!line.trim()) continue;
      const el = node(/^#{1,6} /.test(line) ? "h4" : "p");
      appendText(el, line.replace(/^#{1,6} /, ""));
      content.append(el);
    }
  }
}

function strength(row, domain) {
  if (row.rating == null) return row.calibration_reason || (row.official ? "待定标" : "—");
  const block = node("div");
  block.className = "strength";
  block.append(node("strong", score(row.rating)));
  if (row.calibration_reason) block.append(node("small", row.calibration_reason));
  if (row.low == null || row.high == null) return block;
  const rail = node("div");
  const range = node("i");
  const dot = node("b");
  rail.className = "ci";
  rail.setAttribute("aria-hidden", "true");
  const scale = (value) => (100 * (value - domain[0])) / Math.max(1, domain[1] - domain[0]);
  range.style.left = scale(row.low) + "%";
  range.style.width = scale(row.high) - scale(row.low) + "%";
  dot.style.left = scale(row.rating) + "%";
  rail.append(range, dot);
  block.append(rail, node("small", score(row.low) + " … " + score(row.high)));
  return block;
}

function winBar(value) {
  const wrap = node("span", percent(value));
  if (value != null) {
    const bar = node("progress");
    bar.className = "ratebar";
    bar.max = 1;
    bar.value = value;
    bar.setAttribute("aria-label", "胜率");
    wrap.append(bar);
  }
  return wrap;
}

function featured(matches) {
  const box = $("featured");
  const verified = matches.filter(hasReplay);
  $("replay-count").textContent = verified.length.toLocaleString();
  const maxFeatured = 6;
  const pairs = new Set();
  const chosen = [];
  for (const m of verified) {
    const key = m.bots.map((b) => b.id).sort().join("|");
    if (!pairs.has(key)) chosen.push(m);
    pairs.add(key);
    if (chosen.length === maxFeatured) break;
  }
  for (const m of verified) {
    if (chosen.length >= maxFeatured) break;
    if (!chosen.includes(m)) chosen.push(m);
  }
  for (const m of chosen) {
    const card = node("article");
    card.className = "feature";
    const header = node("div");
    header.className = "feature-top";
    const leftTags = node("div");
    const trackNames = { legacy: "历史对局", cross: "跨赛道", code: "C++20", model: "ONNX" };
    leftTags.append(badge(trackNames[m.track] || m.track, m.track === "model" ? "model" : ""));
    if (isScored(m)) {
      leftTags.append(badge(
        m.winner === null ? "平局" : m.winner === 0 ? "👑 A 席胜" : "👑 B 席胜",
        m.winner === null ? "official" : "winner-crown",
      ));
    }
    header.append(leftTags, receiptLink(m.id, "#" + m.id.slice(0, 8) + " ↗"));
    card.append(header);

    const vs = node("div");
    vs.className = "feature-vs";
    m.bots.forEach((bot, i) => {
      const seat = node("div");
      seat.className = "feature-seat" + (isScored(m) && m.winner === i ? " is-winner" : "");
      seat.append(
        badge(i ? "B" : "A", i ? "seat-b" : "seat-a"),
        botButton(bot),
        node("small", deckLabel(m.decks[i])),
      );
      vs.append(seat);
    });
    card.append(vs, replayButton(m, "▶ 观看 2D 回放"));
    box.append(card);
  }
  $("all-replays").hidden = !verified.length;
  $("all-replays").href = "?track=all&replays=1#games";
  if (!chosen.length) {
    const empty = node("p", "本赛季尚无公开回放。你也可以点击右上角「打开本地回放器」直接拖入 .json.gz 观战。");
    empty.className = "empty";
    box.append(empty);
    return;
  }
  $("watch").onclick = (event) => {
    event.preventDefault();
    openReplay(chosen[0]);
  };
}

function deckLabel(deck) {
  const id = String(deck.id);
  if (id.startsWith("custom-")) return "自组 · " + id.slice(7, 13);
  return deckArchetypes[id] ? `${id} · ${deckArchetypes[id]}` : id;
}

function score(value) {
  if (!Number.isFinite(value)) return "—";
  const rounded = Number(value.toFixed(2));
  return (rounded > 0 ? "+" : "") + rounded;
}

function hasInterval(row) {
  return Number.isFinite(row.low) && Number.isFinite(row.high);
}

function midpoint(row) {
  return hasInterval(row) ? (row.low + row.high) / 2 : row.rating;
}

function displayName(row) {
  const name = botName(row.version);
  if (!row.official) return name;
  return row.id === "moonlight_ppo_basic_128" ? "PPO Basic 128" : name[0].toUpperCase() + name.slice(1);
}

const benchmarkNotes = {
  weak: "定时左路出牌",
  mid: "基础防守，进攻弱塔",
  strong: "兼顾双路压力、法术和技能（0 分基准）",
  moonlight_ppo_basic_128: "强化学习 · ONNX CPU 参考模型",
  expert: "E24 · 估费记牌，比较两路攻防",
  master: "M169 · 限时推演落点与对手应对",
};

function showPoint(row, board) {
  const panel = $("axis-detail");
  panel.replaceChildren(node("strong", displayName(row)));
  panel.append(node("span", (hasInterval(row) ? "区间中点 " : "无区间 · 采用 BT ") + score(midpoint(row))));
  if (hasInterval(row)) {
    panel.append(
      node("span", "95% CI [" + score(row.low) + ", " + score(row.high) + "]"),
      node("span", "正式 BT " + score(row.rating)),
    );
  }
  if (row.official) {
    if (board !== "s2") panel.append(node("span", benchmarkNotes[row.id] || row.name));
    panel.append(link("https://github.com/Sterling-Wong/CR-online-benchmark/tree/main/bots/" + row.id, "查看源码 ↗"));
  } else {
    const profile = profileLink(row, board);
    profile.textContent = "选手档案 →";
    panel.append(profile);
  }
}

function renderAxis(rows, board) {
  const axis = $("axis");
  const points = rows.filter((r) => Number.isFinite(midpoint(r))).sort((a, b) => midpoint(a) - midpoint(b));
  if (!points.length) {
    const empty = node("p", "暂无已定标的选手或陪练。");
    empty.className = "empty";
    axis.replaceChildren(empty);
    $("axis-detail").replaceChildren();
    return;
  }
  const lo = Math.min(0, midpoint(points[0]));
  const hi = Math.max(0, midpoint(points.at(-1)));
  const rawStep = Math.max(1, (hi - lo) / 9);
  const base = 10 ** Math.floor(Math.log10(rawStep));
  const step = base * [1, 2, 5, 10].find((x) => x * base >= rawStep);
  const min = Math.floor(lo / step) * step;
  const max = Math.max(min + step, Math.ceil(hi / step) * step);
  const selected = points.find((r) => !r.official && r.rank === 1) ||
    points.find((r) => r.id === (board === "s2" ? "weak" : "strong")) || points[0];
  const ruler = node("div");
  ruler.className = "ruler";
  const offset = (v) => ((v - min) / (max - min)) * 100 + "%";
  for (let tick = min; tick <= max; tick += step) {
    const mark = node("span", score(tick));
    mark.className = tick ? "tick" : "tick zero";
    mark.style.left = offset(tick);
    ruler.append(mark);
  }
  const buttons = points.map((row) => {
    const point = node("button");
    point.className = "point " + (row.official ? "anchor" : "entrant");
    point.style.left = offset(midpoint(row));
    point.title = botName(row.version) + " · " + score(midpoint(row));
    const label = node("span");
    const name = (row.rank ? "#" + row.rank + " " : "") + displayName(row);
    label.append(node("b", name), node("strong", score(midpoint(row))));
    point.append(label);
    point.setAttribute("aria-pressed", String(row === selected));
    point.onclick = () => {
      for (const button of buttons) button.setAttribute("aria-pressed", String(button === point));
      showPoint(row, board);
    };
    ruler.append(point);
    return point;
  });
  axis.replaceChildren(ruler);
  showPoint(selected, board);
  function layout() {
    const ends = [];
    buttons.forEach((button, i) => {
      const width = button.offsetWidth;
      button.style.marginLeft = -width / 2 + "px";
      const x = button.offsetLeft + width / 2;
      let lane = i % 2;
      if (ends[lane] > x - width / 2) {
        lane = 0;
        while (ends[lane] > x - width / 2) lane++;
      }
      ends[lane] = x + width / 2 + 12;
      button.classList.toggle("below", lane % 2 === 1);
      button.style.setProperty("--stem", 22 + Math.floor(lane / 2) * 58 + "px");
    });
    axis.style.paddingTop = 22 + Math.ceil(ends.length / 2) * 58 + "px";
    axis.style.paddingBottom = 48 + Math.floor(ends.length / 2) * 58 + "px";
  }
  layout();
  const viewport = axis.parentElement;
  const active = buttons[points.indexOf(selected)];
  viewport.scrollLeft = ruler.offsetLeft + active.offsetLeft + (active.offsetWidth - viewport.clientWidth) / 2;
  new ResizeObserver(layout).observe(ruler);
}

function rankBadge(row) {
  if (row.official) return badge(row.candidate ? "候选锚点" : "官方陪练", "official");
  if (!row.rank) return badge("待定标", "official");
  const cls = row.rank <= 3 ? `rank-${row.rank}` : "rank";
  const prefix = row.rank === 1 ? "👑 " : "";
  return badge(prefix + "#" + row.rank, cls);
}

function initBoards() {
  const titles = { overall: "综合实力榜", s1: "S1 固定卡组榜", s2: "S2 历史成绩" };
  const requested = search.get("board");
  const board = Object.hasOwn(titles, requested) ? requested : currentSeason === "s2" ? "s2" : "overall";
  const rows = data.leaderboard[board] || [];
  const season = board === "s2" ? "s2" : "s1";
  const official = (data.benchmarks?.[season] || []).map((r) => ({ ...r, official: true, version: r }));
  const all = [...rows, ...official];
  $("board-title").textContent = titles[board];
  $("board-scale").textContent = board === "s2"
    ? "S2 暂未开放 · 历史验收数据不计入总榜"
    : "总榜 100% 采用 S1 成绩 · Strong = 0 · 官方陪练不占选手名次";
  const pending = rows.filter((r) => !Number.isFinite(midpoint(r))).length;
  $("board-status").textContent = !rows.length
    ? (board === "s2" ? "暂无历史成绩。" : "当前展示六位官方锚点，首批选手完成正式赛程后将同榜竞技。")
    : pending ? pending + " 位选手尚未定标，暂不在横轴显示。" : "";
  renderAxis(all, board);

  const trackControl = $("board-track");
  const toolControl = $("board-tool");
  const tools = (v) => [...new Set([v.model, v.tool].filter(Boolean))];
  const options = new Set(rows.flatMap((row) => tools(row.version)));
  for (const value of [...options].sort()) appendOption(toolControl, value, value);
  toolControl.parentElement.hidden = !options.size;
  const values = all.flatMap((r) => [r.low, r.rating, r.high]).filter(Number.isFinite);
  const domain = [Math.min(0, ...values) - 20, Math.max(0, ...values) + 20];

  function renderBoard() {
    const grid = $("leaderboard");
    grid.replaceChildren();
    const filtered = all.filter(({ version }) =>
      (!trackControl.value || version.track === trackControl.value) &&
      (!toolControl.value || tools(version).includes(toolControl.value)),
    );
    filtered.sort((a, b) => (b.rating ?? -Infinity) - (a.rating ?? -Infinity));
    const columns = ["名次", "选手 / 锚点", "赛道与技术栈", "BT 实力值 · 95% CI", "区间中点"];
    if (rows.length) columns.push("胜 / 负 / 平", "胜率", "更新日期 UTC");
    table(grid, columns, filtered.map((row) => {
      const version = row.version;
      const identity = node("div");
      const info = node("div");
      identity.className = "identity";
      const initial = node("span", displayName(row).slice(0, 1).toUpperCase());
      initial.className = "avatar";
      if (row.official) initial.dataset.id = row.id;
      initial.setAttribute("aria-hidden", "true");
      if (row.official) {
        info.append(
          link("https://github.com/Sterling-Wong/CR-online-benchmark/tree/main/bots/" + row.id, displayName(row)),
          node("small", board === "s2" ? row.name : benchmarkNotes[row.id] || row.name),
        );
      } else {
        info.append(profileLink(row, board), node("small", version.author || version.event_entrant || "—"));
      }
      identity.append(initial, info);
      const stack = node("div");
      stack.append(badge(version.track === "code" ? "C++20" : "ONNX", version.track));
      if (row.lineup_label) stack.append(badge(row.lineup_label));
      if (tools(version).length) stack.append(node("small", tools(version).join(" · ")));
      const cells = [
        rankBadge(row),
        identity,
        stack,
        strength(row, domain),
        hasInterval(row) ? score(midpoint(row)) : "—",
      ];
      if (rows.length) {
        cells.push(
          row.wins == null ? "—" : totals([row.wins, row.losses, row.draws]),
          winBar(row.win_rate),
          row.updated_at ? new Date(row.updated_at * 1000).toISOString().slice(0, 10) : "—",
        );
      }
      return cells;
    }));
  }

  for (const item of $("boards").querySelectorAll("[data-board]")) {
    const key = item.dataset.board;
    item.href = seasonLocation(key === "s2" ? "s2" : "s1") + "?board=" + key + "#rankings";
    item.hidden = key === "s2" && currentSeason !== "s2" && board !== "s2";
    if (key === board) item.setAttribute("aria-current", "page");
  }
  for (const control of [trackControl, toolControl]) control.addEventListener("input", renderBoard);
  renderBoard();
}

initBoards();
featured(data.matches);

function renderCompetitionProfile(id, query) {
  const parent = $("profile-competition");
  parent.replaceChildren();
  const board = data.leaderboard[currentSeason] || [];
  const entry = board.find((row) =>
    row.id === id &&
    (!query || [row.version.commit, row.version.sha256, row.version.name, row.version.author].some((value) =>
      String(value ?? "").toLowerCase().includes(query),
    )),
  );
  if (!entry?.lineup) return;

  parent.append(node("h3", "出战阵容 " + entry.lineup_label));
  const towers = { 159000000: "公主塔", 159000001: "炮手", 159000002: "匕首公爵夫人", 159000004: "皇家厨师" };
  table(
    parent,
    ["阵容槽", "卡组", "塔兵", "胜／负／平", "胜率"],
    entry.lineup.map((deck) => [
      String(deck.slot + 1),
      deck.cards.join(" · "),
      towers[deck.tower] || String(deck.tower ?? "—"),
      totals(deck.games),
      winBar(deck.win_rate),
    ]),
  );
  parent.append(node("h3", "对 S1 流派战绩"));
  const matrix = node("div");
  matrix.className = "matrix-cards";
  for (const item of entry.archetypes) {
    const cell = node("article");
    cell.append(
      node("strong", [item.id, item.name].filter(Boolean).join(" ")),
      node("div", totals(item.games)),
      winBar(item.win_rate),
    );
    matrix.append(cell);
  }
  parent.append(matrix);
  parent.append(node("h3", "决斗系列赛"));
  table(
    parent,
    ["系列赛", "对手", "系列赛结果", "胜／负／平"],
    entry.series.map((item) => [
      item.series,
      item.opponent,
      item.games[0] === item.games[1] ? "平局" : item.games[0] > item.games[1] ? "胜" : "负",
      totals(item.games),
    ]),
  );
}
