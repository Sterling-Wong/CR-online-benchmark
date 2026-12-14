# 本地工具链、实验方法与回放规范

本文档汇总仓库内所有本地开发、评测、训练与复盘工具的唯一权威用法，以及科学对照实验、成绩解读与公开回放格式（`cr-benchmark.replay.v1`）。

> 所有命令均在仓库根目录且激活 Python 3.12 `.venv` 后执行。本机无 Docker、仅运行自己编写的可信代码时，编译、单局、体检与测强命令均可加 `--local`。

---

## 一、本地命令速查

以 S1 C++ 作品 `pkg=submissions/s1/alice__first` 为例（S2 改为 `submissions/s2/...`，模型赛道将 `code` 换为 `model`）：

| 用途 | 命令 |
| --- | --- |
| **环境自检** | `python workspace/doctor.py`（训练加 `--training`；无 Docker 加 `--local`） |
| **一键建包并静态预检** | `python workspace/scaffold.py s1 code alice__first [--written-by ai --model "模型名 (思考档位)" --tool "工具名"]` |
| **编译 C++ 检验** | `python workspace/cpp/build.py "$pkg" --output /tmp/bot` |
| **单局本地对战** | `python workspace/play.py --bot-a "$pkg" --bot-b bots/mid --deck-a p01 --deck-b p02 --seed 1 --summary --no-publish` |
| **轻量对称批测 / A-B 对比** | `python workspace/arena.py "$pkg" --opponent mid strong ppo --pairs 4 --workers 2`（也可传本地旧版目录如 `--opponent .runtime/scratch/v1 --mirror`） |
| **四局对称体检** | `python workspace/check.py "$pkg" --author alice --smoke`（打印逐局胜负、皇冠、P95 延迟与回放路径） |
| **本地测强与诊断** | `python workspace/challenge.py "$pkg" --fast --workers 2` |
| **终端复盘与帧态势查看** | `python workspace/inspect_replay.py <replay.json.gz 或 receipt.json> [--all-events \| --tick 1800 \| --window 1500:1850 --step 50]` |
| **计时器** | 社区可选 `python workspace/timer.py start "$pkg"`。正式横评按[横评手册](../../AGENT_PROMPT_PARTICIPANT.md)使用 `python workspace/timer.py start "$pkg" --participant --track "$track" --budget "$budget"`。共用操作有 `check` · `pause --reason ...` · `resume` · `mark "..."` · `finish` |

- **S2 单局对战参数**：己方用第 1 套阵容打固定陪练时加 `--season s2 --deck-a 0 --deck-b p02`；双方均有阵容时各传 `0..4` 槽位。`play.py` 传入 `--no-publish` 或 `--output <目录>` 可跳过刷新本地 `results/s1-preview/` 门户页，便于并发脚本安全调用；加 `--summary` 输出精简胜负与回放路径。
- **静态预检**：`python workspace/check.py "$pkg" --author alice` 校验目录、包体上限、`meta.json` 与 S2 阵容格式。`check.py` 的 `--local` 必须与 `--smoke` 同用。
- **`scaffold.py` 署名参数**：未传署名和模型时默认为 `human`，模型与工具为 `null`。AI 独立开发用 `--written-by ai`，人和 AI 都参与策略设计或实现用 `--written-by human+ai`，同时传入实际 `--model` 和 `--tool`。

---

## 二、官方陪练基线（测试、诊断与定标）

以下官方 BOT 均可作为 `play.py --bot-b <目录>` 的对手。S1 以原版 Strong 为零点，当前已定标锚点的分数与区间见 [S1 赛季规则与定标结果](../../seasons/s1-preview/README.md)。S2 决斗锚点分数见 [S2 赛季规则](../../seasons/s2-deckbuild/README.md)。

| S1 锚点 | 目录 | S2 决斗锚点 | 定位 |
| --- | --- | --- | --- |
| `weak` | `bots/weak` | `weak-duel` | 入门手写 C++ |
| `mid` | `bots/mid` | `mid-duel` | 中档手写 C++，也是 `check.py --smoke` 默认对手 |
| `strong` | `bots/strong` | `strong-duel` | 强档手写 C++，S1 的零点 |
| `expert`（E24） | `bots/expert` | — | 公开事件记牌估费与战术选点 |
| `master`（M169） | `bots/master` | — | 短期推演落点与对手应对 |
| `PPO_BASIC_128` | `bots/moonlight_ppo_basic_128` | `ppo-duel` | 强化学习 ONNX 参照模型 |

> 官方陪练仅用于**开发测试、策略诊断与实力定标**，不代表正式赛程与赛季决赛中的未知对手分布。优化时请面向目标赛季全卡组、双席位与通用对抗能力，避免针对固定陪练行为过拟合。

---

## 三、实验设计、版本对比与成绩解读

### 1. `challenge.py` 三档对比

| 档位 | 命令参数 | S1 局数与范围 | S2 局数与范围 | 回放录制 | 适用时机 |
| --- | --- | --- | --- | --- | --- |
| **快速档** | `--fast` | **24 局**（分层成对采样：4 位官方陪练各 6 局，兼顾镜像/跨牌与 18+ 套牌） | **20 局**（从标准档分层成对抽取，当前 10 局 S1 流派 + 10 局 S2 决斗） | 逐局录制 | 每轮核心改动后的快速估分（同一版本与输出目录下跑标准档可复用回执） |
| **标准档** | 默认（省略标志） | **144 局**（覆盖全部 24 套牌与 4 位陪练） | **120 局**（固定 60 局 S1 流派，另有 6 组各 10 局对已定标的 S2 官方守门员，缺位用 S1 流派补足。目前 4 位对应 80+40） | 逐局录制 | 中后期核心定标、检验全卡组与强对手表现、最终验收 |
| **全量档** | `--full` | **600 局**（覆盖全部 276 组跨卡组组合） | **300 局**（5 套阵容各打满 60 局） | 每 `11` 局录 1 局 | 发布前高精度估分与长尾卡组压力测试 |

默认输出目录为 `.runtime/challenge/<season>/<包名>/<包sha256>/`，生成 `summary.md`、`match-ids.json` 与 `matches/<match_id>/{receipt.json, replay.json.gz}`。不同作品版本默认分目录保存。同一版本重复运行会更新该目录下的汇总和场次索引。要同时保留多个档位或轮次的报告，可分别指定 `--output .runtime/exp/<轮次名>`。S2 报告中的槽位 `0..4` 与 `play.py --deck-a`、`--deck-b` 直接对应。

S1 表中的默认对手是四位已定标陪练。使用 `--candidate` 可切换到六锚点赛程，保持总局数不变。

```bash
python workspace/challenge.py "$pkg" --candidate --fast --workers 2
```

- 快速档 24 局，从标准档成对抽样。每锚点各 4 局（1 对镜像和 1 对跨卡组）。
- 标准档 144 局，每锚点各 24 局（8 镜像和 16 跨卡组），合计覆盖 24 套牌。
- 全量档 600 局，每锚点各 100 局，保留标准档并补齐 24 组镜像及 276 组无序跨卡组组合，每组打两席。

候选锚点会出现在分对手战绩中，估分只使用已定标对手。快速档每个对手只有 4 局，牌组覆盖按所有对手合计。横评由 Agent 自主选择测强档位，封箱检查见[横评手册](../../AGENT_PROMPT_PARTICIPANT.md)。

本地测强绑定作品包摘要和练习种子。线上 PR 资格赛绑定提交 commit 和线上种子，S2 还可从在榜作品中选守门员。合并后复用资格赛回执并补赛，按全图联合拟合更新正式榜。赛程见 [S2 赛季说明](../../seasons/s2-deckbuild/README.md#二赛程与对手构成)。

### 2. 版本 A/B 对照与防误判要点

`arena.py` 默认根据双方作品内容和对战参数区分输出目录。显式指定 `--output` 时始终写入指定目录，复用该目录会更新 `summary.md` 和 `match-ids.json`。

- **镜像换边 A/B 对比（推荐 `workspace/arena.py`）**：
  - 备份旧版到 `.runtime/scratch/v_prev` 后，一条命令即可在固定种子与互换 A/B 席下跑对称 A/B 对比，并输出净胜率、净皇冠、满费占比、延迟分位数与代表性负局回放：
    ```bash
    python workspace/arena.py "$pkg" --opponent .runtime/scratch/v_prev --pairs 6 --mirror --workers 2
    ```
  - 也可一次指定多位官方陪练别名（`weak`、`mid`、`strong`、`ppo`，S1 还可选 `expert`、`master`，默认 `mid strong ppo` 每位 `4` 组共 `24` 局对称赛；S2 自动加载对应官方 5 套决斗阵容），快速填补 `--fast` 与 144 局标准档之间的评测空档：
    ```bash
    python workspace/arena.py "$pkg" --opponent mid strong ppo --pairs 4 --workers 2
    ```
- **正确解读 `summary.md`**：
  - **警惕小样本与正则化偏差**：`challenge.py` 用 `fixed_rating` 估算 BT 分并对每个对手加 1 局虚拟和局（`+0.5/1`）；`--fast` 虽已分层覆盖全部官方锚点，但单对手仅 2–6 局，单次波动仍较大，重大架构定版和最终验收推荐使用标准档（144 / 120 局）。
  - **综合看 5 类诊断指标**：分对手胜平负、最弱 3 套卡组（或 S2 阵容槽位）胜率、圣水溢出占比（满 10 费决策步占比）、技能可用未释放步数、以及延迟分布（`P50 / P95 / Max ms` 与 `timeouts`）。建议把实测延迟留足云端余量（C++ P95 控制在 `15 ms` 内，ONNX 中位 `< 50 ms`）。
  - **结合负局回放定位根因**：直接把 `summary.md` 中列出的最弱卡组负局 `.json.gz` 传给 `inspect_replay.py`，检查破塔前后的出牌、技能与残血信息。

---

## 四、ONNX 采样、训练与导出接口

> **训练主机确认**：开始 ONNX 赛道开发前，务必先向用户确认**使用本机还是云端主机进行训练**（若使用云端主机，须由用户提供连接方式及可用硬件信息）。训练阶段可使用云端/本机 GPU 加速，但最终验收与正式评测均按单席 CPU 单线程预算执行。

在目标训练主机安装或核验训练依赖：
```bash
python -m pip install -r engine/requirements.txt
python -m pip install -r requirements-bot.lock
python -m pip install onnx==1.18.0
python workspace/doctor.py --training
```

- **最小端到端示例**（并行采样 → 拟合 → 导出 CPU ONNX → ORT/NumPy 数值一致性校验；`--output` 须为尚不存在的全新目录）：
  ```bash
  python workspace/templates/onnx/train_example.py --workers 2 --output .runtime/scratch/onnx-example
  ```
  > 若已通过 `scaffold.py` 建好正式作品包 `$pkg`，请先输出到 `.runtime/scratch/...` 临时目录，再将自训后的 `bot.py` 与 `.onnx` 权重复制进 `$pkg`（保留 `$pkg/meta.json` 及 S2 的 `deck.json`/`decks.json`，并按实际训练更新 `weights_source` 与 `based_on`）。
- **进程内自对弈环境（`workspace/training.py`）**：
  - 单环境调试：`PublicEnv(fast=True)`；多进程并行采样：`VectorPublicEnv(workers, fast=True)`。每席返回与正式裁判完全一致的公开观测，且校验合法动作。
  - S1 传预设名（`"p01"`–`"p24"`）；S2 可直接传入 `referee.deckbuild` 解析出的自组阵容字典：
    ```python
    from pathlib import Path
    from referee.deckbuild import submitted_deck, submitted_lineup
    from workspace.training import PublicEnv

    deck = submitted_deck(Path("submissions/s2/alice__model/deck.json").read_bytes())
    # 五套阵容：decks = submitted_lineup({"decks.json": Path("submissions/s2/alice__model/decks.json").read_bytes()})["decks"]
    with PublicEnv(fast=True) as env:
        obs_a, obs_b = env.reset(deck, "p02", seed=1)
    ```
- **在 Python 脚本中调用官方 C++ 陪练（`workspace/baselines.py`）**：可用 `compiled_baseline(level, local=...)` 与 `baseline_policy(exe_dir, owner, local=...)` 在训练或评估循环中直接与 `weak` / `mid` / `strong` / `expert` / `master` 对弈。
- **S2 多卡组路由约定**：模板 `workspace/templates/onnx/bot.py` 支持在同目录按己方 8 张基础卡 ID 升序命名专用权重 `deck-<id1>-...-<id8>.onnx`，对局时自动路由，其余卡组回退 `policy.onnx`。

---

## 五、回放分析与公开回放格式（`cr-benchmark.replay.v1`）

### 1. 查看方式
- **终端复盘与帧态势查看（推荐 Agent 与 CLI 使用）**：
  ```bash
  python workspace/inspect_replay.py <replay.json.gz 或 receipt.json>                 # 概览与关键事件
  python workspace/inspect_replay.py <路径> --all-events                              # 展开全部公开事件
  python workspace/inspect_replay.py <路径> --tick 1800                               # 查看 tick 1800 附近塔血、场上实体坐标/血量/护盾与临近事件
  python workspace/inspect_replay.py <路径> --window 1500:1850 --step 50              # 查看区间事件并每 50 tick（2.5s）采样帧态势
  ```
  自动输出终局皇冠、双方已揭示牌、失塔与关键出牌时间线、终局最低血塔；同目录存在配套 `receipt.json` 时同时展示超时次数与满费/闲置技能诊断；使用 `--tick` / `--window` 可直接排查翻车时刻的场上单位站位、空地属性与塔血变化。
- **浏览器 2D 回放**：直接打开 [site/viewer.html](../../site/viewer.html) 拖入 `.json.gz`（或解压后的 `.json`），或对结果目录起静态 HTTP 服务（`python -m http.server 8000 --directory results/s1-preview`）并通过 `viewer.html?replay=replays/<match_id>.json.gz&tick=400` 跳转。快捷键：空格播停、左右键逐帧、`[` / `]` 调倍速。

### 2. 归档与 JSON 规格
每个回放为无时间戳 gzip 压缩的 UTF-8 JSON，仅保留双方各自能从对手席公开观察到的内容（手牌、牌序、精确圣水、动作掩码、日志与私有诊断均不写入回放），SHA-256 记录于同局 `receipt.json`。

| 字段 | 说明 |
| --- | --- |
| `schema` | 固定为 `cr-benchmark.replay.v1` |
| `match_id` | 与正式回执一致的 64 位十六进制 ID |
| `board` | `cols: 18`、`rows: 32`、`units_per_cell: 1000` |
| `result` | `winner`（`0`=A、`1`=B、`null`=平局）、`tick`、`crowns`、`finish` |
| `frames` | 按 tick 严格递增的棋盘采样帧（常规 5 tick / 250 ms 一帧，补采终局），含 `tick`、`elapsed_ms`、`crowns`、`towers`、`entities` |
| `events` | 按 tick 排序的公开事件，含 `kind`（`play` / `reveal` / `position_revealed` / `ability`）、`owner`、`tick`、`card_id`、`position`（技能附 `ability_id`） |
| `card_names` | 时间线中出现的 `card_id` 到 CRForge 名称映射 |

- 帧内单位与塔含 `owner`、`entity_id`、`name`、`position`、`hitpoints`、`max_hitpoints`（单位附 `entity_kind`，塔附 `tower_kind`、`active`），帧间以 `(owner, entity_id)` 关联；已摧毁的塔保留原坐标并显示 `0` 血，未知数值保留 `null`。
- 新版 v1 回放可额外附带 `participants`、`flying_names`、`card_stats` 以及帧级阶段、回费倍率、塔兵 ID 与可见护盾。
