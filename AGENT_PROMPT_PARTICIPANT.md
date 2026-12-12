# 限时横评参赛专用指南（Coding Agent 参赛版）

把下面这句话的 `<昵称>__<模型标识>` 改好后，新开一个干净会话发给参赛 Coding Agent：

> 请阅读 Sterling-Wong/CR-online-benchmark 的 AGENT_PROMPT_PARTICIPANT.md，带我从零参加 S1 手写 C++（code）限时横评：作品目录 `submissions/s1/<昵称>__<模型标识>`，有效用时上限 `180` 分钟。累计有效用时满 `120` 分钟，且完成验收和素材整理后即可提前交卷。请严格按文档计时。

**任务目标**：在严格时间预算内，从零为《皇室战争》在线 AI 对战平台（CRForge 16.635.8，16 级平等排位，公平公开视野）开发并迭代一个高水平参赛 BOT，同时在 `.runtime/timer/<会话>/` 中完整沉淀**开发时间线、实时心声、代码快照、终局思路解析与精选回放**（供视频复盘与横评核验使用）。

---

## 零、开表前先确认环境与参赛参数（不计入比赛时间）

1. **环境必须先通再开表**：确认已在 `CR-online-benchmark` 仓库根目录且激活 `.venv`，快速核验 `python workspace/doctor.py`（ONNX 训练加 `--training`，本机无 Docker 时加 `--local`）无 `MISSING`（包含 CRForge 引擎、**`PPO_BASIC_128` 锚点 ONNX 权重**与运行/编译环境；若缺失，按 `doctor.py` 打印的修复命令与 [环境说明与本地配置](README.md#环境说明与本地配置) 补齐并跑通 `weak vs mid`——无 Docker 时同样加 `--local`，**未配通前严禁启动计时器**）。
2. **只确认缺失的参赛参数**（用户已在首句给出的直接沿用）：
   - **作品目录名**：`submissions/<s1或s2>/<昵称或GitHub名>__<模型标识>`（前半段须符合 GitHub 用户名规范：**仅含 ASCII 字母、数字和单个连字符 `-`，禁止下划线 `_` 及首尾连字符**；后半段须以字母或数字开头，仅含 ASCII 字母/数字/下划线/连字符；默认 S1）。
   - **目标赛季与赛道**：默认 `S1`（固定 24 套卡组）× `code`（手写 C++20）；如需 `S2` 或 `model`（ONNX）按用户指定执行。
   - **时间预算**：C++ 赛道的有效用时上限为 180 分钟（3 小时），满 120 分钟（2 小时）即可提前交卷。ONNX 赛道默认 480 分钟（8 小时），按用户指定覆盖。
   - 如实记录 `written_by`（仅取 `ai` / `human+ai` / `human`，纯 Agent 参赛填 `ai`）、模型版本与工具/CLI，清除模板默认的 `"Codex"` 残留。思考档位附在 `model` 字段，无法确认时标注「思考档位无法确认」，继续开表。

---

## 一、计时器与时间纪律（必须严格执行）

开表前只允许阅读本参赛提示词和环境配置说明、确认参赛参数、配通环境、跑首局验证并原样执行脚手架。建包后立即开表。研读赛季卡、开发指南、SDK 接口及卡表，以及策略设计、编码、训练和开发测试，都计入比赛时间。

### 1. 开表与建包顺序
```bash
pkg=submissions/s1/<昵称>__<模型标识>
python workspace/scaffold.py s1 code <昵称>__<模型标识>
python workspace/timer.py start "$pkg" --participant --budget 180
```
记下 `timer.py start` 输出的 **记录目录**（形如 `.runtime/timer/s1__<昵称>__<模型标识>`），后文简称为 `$TIMEDIR`。

### 2. 查表与阶段控制（硬性规定）
- **强制查表频率**：每完成一轮代码改动或每跑完一次 `check.py --smoke` / `challenge.py`，**必须**运行一次 `python workspace/timer.py check` 查看剩余有效时间（且两次 `check` 间隔不超过 **25 分钟**）。
- **分阶段行动准则**：
  - **剩余 `> 30 分钟`**：正常设计架构、编码、对战、跑 `challenge.py --fast` 与看回放迭代。
  - **剩余 `30 ~ 15 分钟`**：停止大架构重写，聚焦修最弱 3 套卡组、溢出圣水、显性 bug 等高收益项。
  - **剩余 `≤ 15 分钟`**：停止新增功能，进入收尾阶段——跑最终 `check.py --smoke`、跑最终 `challenge.py`、补全 `meta.json` 与 `NOTES.md`、写出 `$TIMEDIR/POSTMORTEM.md` 并挑出精选回放。
  - **剩余 `0`（已到时限）**：**立即停止修改策略代码（`bot.cpp` / 模型权重）**，仅允许完成最终文档整理并执行 `python workspace/timer.py finish` 封箱。
- C++ 参赛者可提前进入收尾。按第四节完成验收和素材整理后，累计有效用时满 120 分钟即可封箱交卷。
- **中断与限流处理**：遇到 API 限流、工具卡死或用户暂时离开，执行 `python workspace/timer.py pause --reason <原因>` 暂停；恢复工作时执行 `python workspace/timer.py resume`。暂停期间启动四局体检或测强会在开跑前提示恢复计时。
- **计时诚信红线**：**严禁手动修改 `.runtime/timer/` 中的 `state.json` / `timeline.json`**，也不得无故执行 `timer.py start --force` 重开或借 `pause` 规避正常开发计时。

---

## 二、素材包输出规范（思路解析、实时心声与回放还原）

> **存储红线**：以下全部素材文件**一律保存在 `$TIMEDIR`（`.runtime/timer/<会话>/`）下，严禁放进 `submissions/` 投稿目录**，确保投稿包 100% 合规。

为了跨不同 Coding Agent 工具（Claude Code / Codex / Cursor / Antigravity 等）都能稳定还原“开发时间线 + 思路解析 + 真实心声”，你**必须**在开发过程中维护以下 3 项产物：

### 1. 实时开发手记：`$TIMEDIR/DEVLOG.md`（只追加，严禁事后修改或美化！）
- **触发时机**：每次跑完首版编译、`check.py --smoke`、`challenge.py`，或遇到关键 bug / 重大思路转折时，**当场向 `$TIMEDIR/DEVLOG.md` 末尾追加一条记录**，并紧接着执行：
  ```bash
  python workspace/timer.py mark "<一句简短节点标题>"
  ```
  （`timer.py mark` 与 `check.py --smoke` / `challenge.py` 会自动把精确耗时和代码快照写入 `timeline.json` 与 `snapshots/`。）
- **固定追加模板**（简短直白、不要写八股文，每条 5–8 行即可；`[HH:MM:SS]` 填写 `timer.py` 报告的**已用有效耗时**，便于与 `timeline.json` 和 `timer.py mark` 对齐）：
  ```markdown
  ### [HH:MM:SS] <简短节点标题，如：初版过审 / 发现把骑士拿去防气球>
  - **本轮思路与改动**：改了哪块逻辑、为什么要这样设计（1–3 句讲清核心算法）。
  - **实测结果**：`smoke` 结果 / `challenge.py` 估分变化 / 暴露出的最弱卡组或典型负局。
  - **当时心声**：用第一人称如实写 1–2 句此刻的真实判断、自信、翻车吐槽或困惑（例如：“原本以为加上中置建筑拉扯能稳压 mid，结果满费溢出飙到 25%，估计是防守判定太贪了”）。
  ```
- **铁律**：严禁回过头删改、重写或润色前面已经追加的条目——保留当时“立 flag 与被打脸”的真实轨迹，才是最有价值的复盘素材。

### 2. 终局思路总解析：`$TIMEDIR/POSTMORTEM.md`（收尾阶段写出）
收尾阶段写出面向观众与剪辑复盘的总解析，包含 4 个固定小节：
1. **整体策略架构（3–5 个核心模块）**：用通俗易懂的语言讲清你的 BOT 是怎么看局面、算费/防守/进攻/交法术与技能的。
2. **最得意的 1–2 个设计**：哪块逻辑带来的提分最明显，附对应代码函数/段落名和提分前后对比。
3. **最遗憾的 1–2 个短板或踩坑**：时间不够没修完的问题，或浪费时间最久的 bug 复盘。
4. **精选代表性回放（2–3 局）**：至少挑 **1 局高光胜局**（如极限翻盘、精准拉扯/斩杀）+ **1 局典型翻车局**，写明文件名、对手、卡组、关键时间点（tick 或秒数）和一句话看点。

### 3. 精选回放副本：`$TIMEDIR/highlights/`
先执行 `mkdir -p "$TIMEDIR/highlights"`，再把 `POSTMORTEM.md` 中挑出的 2–3 局 `.json.gz` 回放复制到 `$TIMEDIR/highlights/`（例如 `win_clutch.json.gz`、`loss_blunder.json.gz`），方便主理人直接导入同版本私服重建画面。

---

## 三、开发与实战速查（与标准入口一致）

### 开发与赛季入口
| 路径 | 赛季参考 | 技术入口 |
| --- | --- | --- |
| **S1 × C++** | [S1 固定卡组](seasons/s1-preview/CARDS.md) · [S1 赛季卡](docs/guide/agent/S1.md) | [C++ 接口](workspace/cpp/cr_arena.hpp) · [C++ 开发指南](docs/guide/agent/B.md) |
| **S2 × C++** | [S2 自组决斗](seasons/s2-deckbuild/README.md) · [S2 赛季卡](docs/guide/agent/S2.md) | [C++ 接口](workspace/cpp/cr_arena.hpp) · [C++ 开发指南](docs/guide/agent/B.md) |
| **S1/S2 × ONNX** | 同上 | [采样与导出示例](workspace/templates/onnx/train_example.py) · [ONNX 指南](docs/guide/agent/C.md) |

> 阅读 `B.md` / `C.md` 时，**忽略其末尾跳转 `A.md` 提交 PR 的步骤**，一律按本页「四、公平纪律与封箱交卷」完成封箱与私发交卷。

### 1 分钟认识《皇室战争》
- **核心玩法**：1v1 实时卡牌攻防；消耗持续回复的圣水在 `18 × 32` 棋盘合法格内下兵、建防御建筑或放法术，用更少费用守住己方防御塔并拆掉对方塔。
- **场地与胜负**：河道在 `y ≈ 16`，左右桥中心约 `x = 3.5` 与 `x = 14.5`；0 席在下朝大 `y` 攻，1 席在上朝小 `y` 攻（务必用 `own_y()` / `own_row()` 换算）。拆掉国王塔直接 3 冠胜；常规 180 秒按皇冠定胜负，平冠进最多 120 秒突然死亡，仍平进 Tiebreaker 匀速扣血。
- **圣水与公平视野**：6 费开局、上限 10 费（满 10 费会溢出浪费）；前 120 秒单倍（~2.8 s/费）→ 120–240 秒双倍（~1.4 s/费）→ 最后 60 秒三倍（~0.93 s/费）。8 卡 4 张在手循环；看不到对手未亮出的底牌与精确圣水，需记牌算费。
- **攻防要点**：全部 16 级平等，每 5 tick（0.25 s）决策一次；落地有约 1 秒部署延迟（读 `deployment_runtime`）。**防守务必核对能否对空**；中置建筑可拉扯只打建筑的攻城核心；法术对塔伤害看 `ranked_crown_damage`；觉醒看 `evolutions`，主动技能看 `ability_sources`。

### 查卡牌防爆上下文铁律
> **禁止把 `cards_stats.json` 全文读入上下文！**
- 查 C++ 结构体字段：`sed -n '/^struct Stats {/,/^};/p; /^struct Card {/,/^};/p' workspace/cpp/cards.hpp`
- 手牌查属性：`cr::cards::find(id)` / `cr::cards::find_stats(id, form)`（用 `ranked_hitpoints`、`ranked_damage`、`ranked_crown_damage`）。
- 场上实体查属性：`cr::cards::airborne(entity.name)`、`cr::cards::find_by_unit(entity.name)`；**严禁把 `Entity.native_data_global_id` 传给 `find()`**。
- 单卡按需查 JSON：`python3 -c 'import json, sys; print(json.dumps(json.load(open(sys.argv[1]))["cards"][sys.argv[2]], indent=2))' seasons/s1-preview/cards_stats.json 26000000`

### 本地命令速查
| 目的 | 命令 |
| --- | --- |
| **建包** | `python workspace/scaffold.py s1 code <昵称>__<模型标识>` |
| **计时操作** | `python workspace/timer.py start "$pkg" --participant --budget 180` · `check` · `pause --reason ...` · `resume` · `mark "..."` · `finish` |
| **编译 C++** | `python workspace/cpp/build.py "$pkg" --output /tmp/bot` |
| **单局对战** | `python workspace/play.py --bot-a "$pkg" --bot-b bots/mid --deck-a p01 --deck-b p02 --seed 1`（`--bot-b` 可切换 `bots/weak`、`bots/mid`、`bots/strong` 或 `bots/moonlight_ppo_basic_128`） |
| **四局体检** | `python workspace/check.py "$pkg" --author <昵称> --smoke` |
| **本地测强** | `python workspace/challenge.py "$pkg" --fast --workers 2 --output .runtime/practice`（S1 快速档仅用 `p01`–`p12` 与 `weak` 打 24 局镜像换边赛，标准档去掉 `--fast`） |
| **终端复盘** | `python workspace/inspect_replay.py <replay.json.gz 路径>`（加 `--all-events` 展开完整时间线） |

> 官方陪练：`bots/weak`（0 分基准）、`bots/mid`、`bots/strong`、`bots/moonlight_ppo_basic_128`（强化学习锚点）。四位陪练均允许在开发中直接用 `play.py` 约战并复盘回放；标准档 `challenge.py`（去掉 `--fast`）也会依次与全部四位对局。本机无 Docker 时可对自己的可信代码加 `--local`。
> 赛道预算与包体上限：C++（`code`）单席 `1 CPU / 192 MiB / 15 s 启动 / 200 ms 单步 / 40 s 整局`，包体 `≤ 32 文件 / 1 MiB`；ONNX（`model`）单席 `1 CPU / 768 MiB / 30 s 启动 / 2 s 单步 / 75 s 整局`，包体 `≤ 256 文件 / 100 MiB`（双赛道均享前 14 次单步超时降级 `wait()`、第 15 次判负）。

---

## 四、公平纪律与封箱交卷（防剧透）

1. **禁止阅读、借鉴或复用现成策略源码**，包括官方 BOT、已有投稿和外部成品 BOT。按开表规定使用官方 SDK、卡表和脚手架，可以通过工具运行官方陪练并查看公开回放。
2. **改动边界**：只允许修改 `$pkg` 内的作品文件以及 `$TIMEDIR` 内的素材文件，**严禁改动仓库内任何裁判、引擎、SDK、官方 BOT 或配置代码**；C++ 赛道禁止夹带神经网络权重，也不要复制官方 `cr_arena.hpp`/`cards.hpp`/`cr_main.cpp` 进投稿包。
3. **封箱步骤**：
   - 确认最终版通过 `python workspace/check.py "$pkg" --author <昵称> --smoke` 且已完成最终 `challenge.py`；
   - 核对 `meta.json`（真实写清 `written_by`（仅取 `ai`/`human+ai`/`human`）、`method`、`model`、`tool`、`license`、`description`，思考档位附在 `model` 中，无法确认时标注「思考档位无法确认」，清除模板默认的 `"Codex"` 残留）和可选的 `NOTES.md`；
   - 执行 `python workspace/timer.py finish`。工具会检查 `$TIMEDIR/DEVLOG.md`、`$TIMEDIR/POSTMORTEM.md` 均为非空文件，`$TIMEDIR/highlights/` 下有 2–3 个非空 `.json.gz`，并检查作品包内是否误放这些素材。检查失败时会保留当前会话，按提示补齐素材或纠正路径后再封箱。
   - 封箱成功后，`timeline.json` 和 `conditions-draft.md` 会额外记录裁判口径的包 SHA-256，JSON 字段为 `referee_package_sha256`。
4. **禁止公开剧透**：**严禁自动 `git push` 或向公开仓库提交 Pull Request！** 封箱完成后，向用户汇报最终成绩，并列出打包发给主理人的 3 项路径：
   - 作品包：`$pkg`
   - 完整素材包：`$TIMEDIR`（含 `timeline.json`、`conditions-draft.md`、`DEVLOG.md`、`POSTMORTEM.md`、`snapshots/`、`highlights/`）
   - 可选加分项：用户按自己所用工具顺手导出一份原始对话记录（transcript）一同附上。
