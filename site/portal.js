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

function table(parent, columns, rows) {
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
  for (const cells of rows) {
    const row = body.insertRow();
    for (const value of cells) row.insertCell().append(value ?? "—");
  }
  parent.append(grid);
}

function appendOption(select, value, label) {
  const option = node("option", label);
  option.value = value;
  select.append(option);
}

function noteBot(bot) {
  if (bot.id) bots.set(bot.id, {...bots.get(bot.id), ...bot});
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
    const match = data.matches.find((item) => item.id === version ||
      item.bots.some((bot) => bot.commit === version || bot.sha256 === version));
    if (match) return match.track;
  }
  return ["code", "model", "legacy", "cross"].find((track) =>
    data.matches.some((match) => match.track === track) ||
    data.versions.some((bot) => versionTrack(bot) === track)) || "code";
}

const track = chooseTrack();
const trackMatches = data.matches.filter((match) => track === "all" || match.track === track);
const trackVersions = data.versions.filter((bot) => track === "all" || versionTrack(bot) === track);

function botButton(bot) {
  if (!bot.id) return botName(bot);
  const button = node("button", botName(bot));
  button.type = "button";
  button.addEventListener("click", () => {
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
  url.hash = "";
  return link(url, value);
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
  return !query || [bot.name, bot.slug, bot.author, bot.commit, bot.sha256,
    bot.pr ? `#${bot.pr}` : "", matchId].some((value) =>
    String(value ?? "").toLowerCase().includes(query));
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
    const pr = version.pr ? link(
      `https://github.com/Sterling-Wong/CR-online-benchmark/pull/${version.pr}`,
      `#${version.pr}`
    ) : "—";
    const match = matchesById.get(version.match_id);
    const stage = {preview: "标准档已完成", merged: "完整档已归档"}[version.stage];
    const state = stage || compileStates[match?.fault] || states[version.status] || version.status;
    rows.push([pr, botButton(version), version.slug || "—", version.method || "未记录",
      shaLink(version.commit), match?.withdrawn ? `${state} · 已撤榜` : state,
      receiptLink(version.match_id)]);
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
  $("notes-text").textContent = selected?.notes || "";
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
    ([key, version]) => [shaLink(version.commit), shaLink(version.sha256),
      version.method || "未记录", totals(versionCounts.get(key))]
  ));
  const deckSection = $("profile-decks");
  deckSection.replaceChildren(node("h3", "卡组战绩"));
  table(deckSection, ["卡组", "胜／负／平"], [...deckCounts].map(([key, count]) => {
    const deck = cards.get(key);
    const details = node("details");
    details.append(node("summary", deck.id), node("p", deck.cards.join(" · ") || "历史回执未记录卡牌"));
    if (deck.version && deck.version !== deck.id) details.append(node("code", deck.version));
    return [details, totals(count)];
  }));
  const opponentSection = $("profile-opponents");
  opponentSection.replaceChildren(node("h3", "对手战绩"));
  table(opponentSection, ["对手", "胜／负／平"], [...opponentCounts].map(
    ([opponent, count]) => [botButton(bots.get(opponent)), totals(count)]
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
  table(parent, ["BOT", ...ordered.map(botLabel)], ordered.map((id) => [
    botButton(bots.get(id)), ...ordered.map((opponent) => totals(participants.get(id).get(opponent))),
  ]));
}

function replayButton(replay) {
  if (!replay || !/^replays\/[0-9a-f]{64}\.json\.gz$/.test(replay)) return "—";
  const url = `viewer.html?replay=${encodeURIComponent(replay)}`;
  const button = node("button", "播放");
  button.type = "button";
  button.addEventListener("click", () => {
    $("replay-panel").hidden = false;
    $("replay-frame").src = url;
    $("replay-open").href = url;
    $("replay-open").focus();
  });
  return button;
}

function renderMatches(matches) {
  const rows = matches.map((match) => {
    const winner = !isScored(match) ? "—" :
      match.winner === null ? "平局" : match.winner === 0 ? "A 席" : "B 席";
    return [receiptLink(match.id, match.id.slice(0, 12)), botButton(match.bots[0]),
      match.decks[0].id, botButton(match.bots[1]), match.decks[1].id,
      matchState(match), winner, replayButton(match.replay)];
  });
  const parent = $("matches");
  parent.replaceChildren();
  table(parent, ["场次回执", "A 席", "A 席卡组", "B 席", "B 席卡组", "状态", "胜方", "回放"], rows);
}

function renderOperations() {
  const rows = [...data.operations].reverse().map((record) => {
    const targetLinks = node("div");
    for (const id of record.matches || []) {
      targetLinks.append(receiptLink(id, id.slice(0, 12)), " ");
    }
    return [record.id, record.date, operationLabels[record.kind], record.summary, record.reference, targetLinks];
  });
  table($("operations"), ["记录", "日期", "类型", "说明", "公开依据", "场次"], rows);
}

function render() {
  const query = queryInput.value.trim().toLowerCase();
  const versions = trackVersions.filter((job) => botPasses(job, query));
  const matches = trackMatches.filter((match) =>
    match.bots.some((bot) => botPasses(bot, query, match.id)));
  renderProfile(versions, matches, query);
  renderVersions(versions);
  renderMatrix(matches);
  renderMatches(matches);
}

document.title = `${data.title} · CR Benchmark`;
$("season-title").textContent = data.title;
const currentSeason = data.season === "s1-preview" ? "s1" : "s2";
const seasonLocation = (season) => season === currentSeason ? "index.html" :
  season === "s2" ? "s2-deckbuild/index.html" : "../index.html";
$("download-board").href = currentSeason === "s1" ? "LEADERBOARD.md" : "../LEADERBOARD.md";
for (const item of $("archives").querySelectorAll("[data-season]")) {
  item.href = seasonLocation(item.dataset.season) + "?board=" + item.dataset.season + "#archives";
  if (item.dataset.season === currentSeason) item.setAttribute("aria-current", "page");
}
for (const item of trackLinks) {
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
initBoards();
$("replay-close").addEventListener("click", () => {
  $("replay-frame").removeAttribute("src");
  $("replay-panel").hidden = true;
  $("matches").querySelector("button")?.focus();
});
for (const control of [botSelect, methodSelect, queryInput]) control.addEventListener("input", render);
render();
renderOperations();

function percent(value) {
  return value == null ? "—" : (value * 100).toFixed(1) + "%";
}

function ratingText(row) {
  if (!row || row.rating == null) return "—";
  const score = Math.round(row.rating);
  return row.low == null || row.high == null ? String(score) :
    score + " (" + Math.round(row.low) + ", " + Math.round(row.high) + ")";
}

function profileLink(row, board) {
  const season = board === "overall" ? (row.s2 ? "s2" : "s1") : board;
  const version = row[season]?.version || row.version;
  const params = new URLSearchParams({board, track: "all", bot: row.id, version: version.commit});
  return link(seasonLocation(season) + "?" + params + "#profile", botName(version));
}

function initBoards() {
  const titles = {overall: "总榜", s1: "S1 固定卡组榜", s2: "S2 决斗榜"};
  const requested = search.get("board");
  const board = Object.hasOwn(titles, requested) ? requested : currentSeason === "s2" ? "s2" : "overall";
  const rows = data.leaderboard[board] || [];
  $("board-title").textContent = titles[board];
  $("single-season").hidden = board !== "overall";
  const trackControl = $("board-track"), toolControl = $("board-tool"), single = $("board-single");
  const tools = (version) => [version.model, version.tool].filter(Boolean);
  const options = new Set(rows.flatMap((row) => tools(row.version)));
  for (const value of [...options].sort()) appendOption(toolControl, value, value);

  function renderBoard() {
    const grid = $("leaderboard");
    grid.replaceChildren();
    const filtered = rows.filter((row) =>
      (row.rank != null || single.checked) &&
      (!trackControl.value || row.version.track === trackControl.value) &&
      (!toolControl.value || tools(row.version).includes(toolControl.value)));
    const columns = ["名次", "选手", "作者", "赛道", "模型与工具", "阵容", "BT 实力值（95% CI）", "胜率", "日期（UTC）"];
    if (board === "overall") columns.splice(7, 0, "S1", "S2");
    table(grid, columns, filtered.map((row) => {
      const version = row.version;
      const cells = [row.rank == null ? "单科参照" : String(row.rank), profileLink(row, board),
        version.author, version.track === "code" ? "手写 C++" : "ONNX 模型",
        tools(version).join(" · ") || "—", row.lineup_label || "—", ratingText(row),
        percent(row.win_rate), new Date(row.updated_at * 1000).toISOString().slice(0, 10)];
      if (board === "overall") cells.splice(7, 0, ratingText(row.s1), ratingText(row.s2));
      return cells;
    }));
  }

  for (const item of $("boards").querySelectorAll("[data-board]")) {
    if (item.dataset.board === board) item.setAttribute("aria-current", "page");
  }
  for (const control of [trackControl, toolControl, single]) control.addEventListener("input", renderBoard);
  renderBoard();
}

function renderCompetitionProfile(id, query) {
  const parent = $("profile-competition");
  parent.replaceChildren();
  const board = data.leaderboard[currentSeason] || [];
  const entry = board.find((row) => row.id === id && (!query ||
    [row.version.commit, row.version.sha256, row.version.name, row.version.author]
      .some((value) => value.toLowerCase().includes(query))));
  if (!entry?.lineup) return;

  parent.append(node("h3", "出战阵容 " + entry.lineup_label));
  const towers = {159000000: "公主塔", 159000001: "炮手", 159000002: "匕首公爵夫人", 159000004: "皇家厨师"};
  table(parent, ["阵容槽", "卡组", "塔兵", "胜／负／平", "胜率"], entry.lineup.map((deck) =>
    [String(deck.slot + 1), deck.cards.join(" · "), towers[deck.tower] || String(deck.tower ?? "—"),
      totals(deck.games), percent(deck.win_rate)]));
  parent.append(node("h3", "对 S1 流派战绩"));
  table(parent, ["流派", "胜／负／平", "胜率"], entry.archetypes.map((item) =>
    [[item.id, item.name].filter(Boolean).join(" "), totals(item.games), percent(item.win_rate)]));
  parent.append(node("h3", "决斗系列赛"));
  table(parent, ["系列赛", "对手", "系列赛结果", "胜／负／平"], entry.series.map((item) =>
    [item.series, item.opponent, item.games[0] === item.games[1] ? "平局" :
      item.games[0] > item.games[1] ? "胜" : "负", totals(item.games)]));
}
