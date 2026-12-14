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
    ) : version.event_entrant ? "S1 横评" : "—";
    const match = matchesById.get(version.match_id);
    const stage = {preview: "标准档已完成", merged: "完整档已归档", opening: "横评已归档"}[version.stage];
    const state = stage || compileStates[match?.fault] || states[version.status] || version.status;
    rows.push([pr, botButton(version), version.slug || version.event_entrant || "—", version.method || "未记录",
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
  const parent = $("matches");
  parent.replaceChildren();
  const pageSize = 50, totalPages = Math.ceil(matches.length / pageSize);
  const page = Math.max(0, Math.min(Number(parent.dataset.page) || 0, totalPages - 1));
  const rows = matches.slice(page * pageSize, (page + 1) * pageSize).map((match) => {
    const winner = !isScored(match) ? "—" :
      match.winner === null ? "平局" : match.winner === 0 ? "A 席" : "B 席";
    return [receiptLink(match.id, match.id.slice(0, 12)), botButton(match.bots[0]),
      match.decks[0].id, botButton(match.bots[1]), match.decks[1].id,
      matchState(match), winner, replayButton(match.replay)];
  });
  table(parent, ["场次回执", "A 席", "A 席卡组", "B 席", "B 席卡组", "状态", "胜方", "回放"], rows);
  if (totalPages > 1) {
    const nav = node("nav"); nav.className = "more"; nav.setAttribute("aria-label","对局分页");
    for (const [label, target] of [["上一页", page - 1], ["下一页", page + 1]]) {
      const button = node("button", label); button.disabled = target < 0 || target >= totalPages;
      button.onclick = () => { parent.dataset.page = target; renderMatches(matches); };
      nav.append(button);
    }
    nav.append(node("span", (page + 1) + " / " + totalPages)); parent.append(nav);
  }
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
$("season-title").textContent = data.season === "s2-deckbuild" ? "S2 归档对局" : "S1 归档对局";
$("match-count").textContent = data.matches.length.toLocaleString();
$("entrant-count").textContent = new Set(["s1","s2"].flatMap((key) => (data.leaderboard[key] || []).map((row) => row.id + "|" + row.version.track))).size;
const currentSeason = data.season === "s1-preview" ? "s1" : "s2";
const seasonLocation = (season) => season === currentSeason ? "index.html" :
  season === "s2" ? "s2-deckbuild/index.html" : "../index.html";
$("download-board").href = currentSeason === "s1" ? "LEADERBOARD.md" : "../LEADERBOARD.md";
const finals = (currentSeason === "s1" ? "" : "../") + "finals/index.html";
$("finals-link").href = finals;
$("finals-nav").href = finals;
featured(data.matches);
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
  if (!row || row.rating == null) return row?.calibration_reason ? "未定标" : "—";
  const score = Math.round(row.rating);
  return row.low == null || row.high == null ? String(score) :
    score + " (" + Math.round(row.low) + ", " + Math.round(row.high) + ")";
}

function profileLink(row, board) {
  const season = board === "overall" ? (row.s2 ? "s2" : "s1") : board;
  const version = row[season]?.version || row.version;
  const params = new URLSearchParams({board, track: "all", bot: row.id, version: version.commit || version.sha256});
  return link(seasonLocation(season) + "?" + params + "#profile", botName(version));
}

function badge(text, kind = "") {
  const el = node("span", text);
  el.className = "badge " + kind;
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
  block.append(node("strong", Math.round(row.rating).toString()));
  if (row.calibration_reason) block.append(node("small", row.calibration_reason));
  if (row.low == null || row.high == null) return block;
  const rail = node("div"),
    range = node("i"),
    dot = node("b");
  rail.className = "ci";
  rail.setAttribute("aria-hidden", "true");
  const scale = (value) => (100 * (value - domain[0])) / Math.max(1, domain[1] - domain[0]);
  range.style.left = scale(row.low) + "%";
  range.style.width = scale(row.high) - scale(row.low) + "%";
  dot.style.left = scale(row.rating) + "%";
  rail.append(range, dot);
  block.append(rail, node("small", Math.round(row.low) + " … " + Math.round(row.high)));
  return block;
}

function references(board) {
  const refs = data.benchmarks || {};
  if (board !== "overall") return refs[board] || [];
  const ids = new Set([...(refs.s1 || []), ...(refs.s2 || [])].filter((r) => !r.candidate).map((r) => r.id));
  return [...ids].map((id) => {
    const s1 = refs.s1?.find((r) => r.id === id),
      s2 = refs.s2?.find((r) => r.id === id);
    return {
      ...(s1 || s2),
      rating: s1?.overall_rating != null && s2?.rating != null ? (s1.overall_rating + s2.rating) / 2 : null,
      s1,
      s2,
      low: null,
      high: null,
    };
  });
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
  box.replaceChildren();
  const verified = matches.filter((m) => !m.withdrawn && m.replay);
  const chosen = [],
    pairs = new Set();
  for (const m of verified) {
    const key = m.bots
      .map((b) => b.id)
      .sort()
      .join("|");
    if (!pairs.has(key)) {
      pairs.add(key);
      chosen.push(m);
    }
    if (chosen.length === 3) break;
  }
  for (const m of chosen) {
    const card = node("article");
    card.className = "feature";
    card.append(
      node("h3", m.bots.map(botName).join("  vs  ")),
      node("p", m.decks.map((d) => d.id).join("  /  ")),
      replayButton(m.replay),
    );
    box.append(card);
  }
  if (!chosen.length) box.append(node("p", "本赛季尚无可公开播放的对局。"));
}

function initBoards() {
  const titles = { overall: "总榜", s1: "S1 固定卡组榜", s2: "S2 决斗榜" };
  const requested = search.get("board");
  const board = Object.hasOwn(titles, requested) ? requested : currentSeason === "s2" ? "s2" : "overall";
  const rows = data.leaderboard[board] || [];
  const official = references(board).map((r) => ({ ...r, official: true, version: r }));
  $("board-title").textContent = titles[board];
  $("board-scale").textContent = `Bradley–Terry · ${board === "s1" ? "strong" : "weak"} = 0 · 95% CI`;
  $("single-season").hidden = board !== "overall";
  const trackControl = $("board-track"),
    toolControl = $("board-tool"),
    single = $("board-single");
  const tools = (version) => [version.model, version.tool].filter(Boolean);
  const options = new Set(rows.flatMap((row) => tools(row.version)));
  for (const value of [...options].sort()) appendOption(toolControl, value, value);
  const values = [...rows, ...official].flatMap((r) => [r.low, r.rating, r.high]).filter(Number.isFinite);
  const domain = [Math.min(0, ...values) - 20, Math.max(0, ...values) + 20];

  function renderBoard() {
    const grid = $("leaderboard"),
      podium = $("podium");
    grid.replaceChildren();
    podium.replaceChildren();
    const filtered = [...rows, ...official].filter(
      (row) =>
        (row.official || row.rank != null || single.checked) &&
        (!trackControl.value || row.version.track === trackControl.value) &&
        (!toolControl.value || tools(row.version).includes(toolControl.value)),
    );
    for (const row of filtered.filter((r) => !r.official && r.rank && r.rank <= 3)) {
      const card = node("div");
      card.className = "pod";
      card.append(
        node("small", "RANK 0" + row.rank),
        profileLink(row, board),
        node("span", Math.round(row.rating) + " BT"),
      );
      podium.append(card);
    }
    if (!rows.length) {
      const empty = node("p", "本榜尚无完成正式赛程的社区作品。");
      empty.className = "empty";
      grid.append(empty);
    }
    const columns = [
      "名次",
      "选手",
      "作者",
      "赛道",
      "模型与工具",
      "阵容",
      "BT 实力值（95% CI）",
      "胜率",
      "日期（UTC）",
    ];
    if (board === "overall") columns.splice(7, 0, "S1", "S2");
    filtered.sort((a, b) => (b.rating ?? -Infinity) - (a.rating ?? -Infinity));
    table(
      grid,
      columns,
      filtered.map((row) => {
        const version = row.version,
          toolsCell = node("span");
        for (const tool of tools(version)) toolsCell.append(badge(tool, "tool"));
        const cells = [
          row.official ? badge(row.candidate ? "候选陪练" : "官方标尺", "official") :
            (row.rank ?? (row.calibration_reason ? "未定标" : "单科参照")),
          row.official ? row.name : profileLink(row, board),
          row.official ? "官方" : version.author,
          badge(version.track === "code" ? "C++20" : "ONNX", version.track),
          toolsCell.children.length ? toolsCell : "—",
          row.lineup_label ? badge(row.lineup_label) : "—",
          strength(row, domain),
          percent(row.win_rate),
          row.updated_at ? new Date(row.updated_at * 1000).toISOString().slice(0, 10) : "—",
        ];
        if (board === "overall") cells.splice(7, 0, ratingText(row.s1), ratingText(row.s2));
        return cells;
      }),
    );
    grid.querySelectorAll(".official").forEach((el) => el.closest("tr").classList.add("benchmark"));
  }
  for (const item of $("boards").querySelectorAll("[data-board]")) {
    item.href = "?board=" + item.dataset.board + "#rankings";
    if (item.dataset.board === board) item.setAttribute("aria-current", "page");
  }
  for (const control of [trackControl, toolControl, single]) control.addEventListener("input", renderBoard);
  renderBoard();
}

function renderCompetitionProfile(id, query) {
  const parent = $("profile-competition");
  parent.replaceChildren();
  const board = data.leaderboard[currentSeason] || [];
  const entry = board.find(
    (row) =>
      row.id === id &&
      (!query ||
        [row.version.commit, row.version.sha256, row.version.name, row.version.author].some((value) =>
          String(value ?? "")
            .toLowerCase()
            .includes(query),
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
