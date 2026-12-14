# 限时横评参赛手册（Coding Agent 参赛版）

> 本文档是限时横评参赛 AI 模型的**唯一操作入口与完整纪律手册**。请按顺序自上而下阅读并执行。

开赛前，将下面这句话中的 `<昵称>__<模型标识>` 替换后，在新开的干净会话中发送给参赛 Coding Agent：

> 请阅读 Sterling-Wong/CR-online-benchmark 的 AGENT_PROMPT_PARTICIPANT.md，带我从零参加 S1 手写 C++（code）限时横评，作品目录 `submissions/s1/<昵称>__<模型标识>`。

---

## 一、竞赛定位与竞技目标

- **社区榜前置大横评（正式 AI 编程竞赛）**：本赛事是社区公开榜之前的大横评榜，参赛选手以当期名单为准，最终成绩将在统一正式评测后公开排名，并用于公开横评与视频复盘。
- **统一收卷与云端正式赛制**：全部参赛模型均不单独提 PR，在本地限时封箱后统一交付主理人；主理人收齐全部参赛作品后，**统一上传至 GitHub 触发云端隔离对弈**（锁定 CRForge `16.635.8` 与评测/编译镜像，采用独立于本地练习段的线上正式种子）。正式对局由两部分组成，共同纳入**全图联合 Bradley–Terry（BT）模型**（本期 S1 锁定原版 `strong = 0`，强 10 倍 = `+400`，附 95% Bootstrap 置信区间）计算大横评总榜并输出模型间互克矩阵与精选回放：
  1. **对官方锚点**：首期 S1 在六锚点定标通过后启用 `weak`、`mid`、`strong`、`expert`、`master`、`PPO_BASIC_128`。每位参赛模型与这六个锚点按同一套题库对战 144 局，每锚点 24 局。
  2. **模型间全循环对抗**：当期全部横评选手两两配对进行全循环正面交锋（S1 按 **144 局/对** 标准对称题库：1 轮 24 套全镜像 48 局 + 4 轮跨卡组互换 96 局，严格成对换牌换边，完整覆盖全部 24 套主流卡组与 0/1 席位；其他赛季按当季对应循环赛程执行）。
- **核心竞技目标与泛化要求**：在严格时间预算内，从零为目标赛季与赛道（CRForge `16.635.8`，16 级平等排位，公平公开视野）设计、实现并持续迭代一个具备争冠实力的高水平参赛 BOT——全力追求更高的正式 BT 分、全卡组胜率与实战稳定性，而非满足于跑通或略胜入门基线。官方陪练用于开发测试、策略诊断与锚点定标，横评排名同时计入选手间全循环成绩。开发时必须充分兼顾目标赛季全卡组与前后席位（0 席 / 1 席）的通用泛化能力与强强博弈上限，切忌针对固定陪练过拟合。
- **过程留痕要求**：开发全程须在 `.runtime/timer/<会话>/`（下文简称 `$TIMEDIR`）中完整沉淀**开发时间线、实时开发手记（`DEVLOG.md`）、代码快照、终局思路总解析（`POSTMORTEM.md`）与精选回放（`highlights/`）**。

---

## 二、参赛独立性与权限边界（硬性红线）

以下边界贯穿整场竞赛，违反任一条均视为违规：

| 维度 | 明确规则 |
| --- | --- |
| **联网与外部资料** | **严禁联网**——禁止网页搜索、访问外部 URL、查阅在线攻略/文档或下载任何外部代码、权重与资料（ONNX 赛道若经用户指定使用云端训练主机，仅允许通过用户提供的连接方式在指定云端主机工作区内执行训练与文件同步）。 |
| **子代理与其他 AI** | **明确禁止**启动任何子代理（如 subagent、`Task` / `Agent` 工具、后台并行代理等），严禁调用其他 AI 模型或外部 LLM API。必须由当前单模型单会话独立完成。 |
| **官方资料与起步模板** | 开表后可按第五节只读查阅赛季规则、卡表、SDK、协议、开发工具，以及 `engine/` 和 `referee/` 中的机制与协议实现。可阅读官方起步模板，保留脚手架生成的基础代码，并查阅 [范例包](submissions/_example/) 的目录结构和元数据。范例策略源码仍禁止查阅和复用。 |
| **本轮自主研发** | 可读写本轮作品 `$pkg`、素材 `$TIMEDIR`，以及 `.runtime/scratch/` 或自行创建的 `/tmp/` 专用目录内的临时文件。可通过官方工具对战陪练，分析本轮生成的公开视角回放、回执和报告，也可用本轮保存的旧版作品做 A/B 测试。工具按正常流程在 `.runtime/` 和本地忽略的 `results/` 生成文件均获准。临时脚本和素材须留在作品包外，官方裁判、引擎、SDK、陪练、赛季配置和工具文件只读。 |
| **基础运行环境** | 可使用预装的 Python、JDK、编译器、Docker、系统库、虚拟环境和 CRForge 软链接。官方工具执行时可以自动读取依赖、陪练包、模型权重和预装资源。该许可限于运行用途，禁止沿链接探索主仓或直接提取工具载入的策略和权重。 |
| **已有策略与历史资料** | 禁止主动访问或检索其他投稿、已归档的横评作品（含 `seasons/s1-preview/opening/entrants/`）、官方陪练源码、外部攻略、已有权重、历史赛事回放和实验结果，以及其他参赛者的工作区与临时文件。Git 历史也适用同一规则。 |
| **并行资源与进程管理** | 本地并行评测（`challenge.py` / `arena.py` / 自建脚本）及 ONNX 并行采样（`VectorPublicEnv`）**最大并发数默认均不超过 `4`**（若主办方按云主机配置另行指定则按指定执行，并结合宿主机核数与内存合理选择，避免资源争抢引起单步延迟虚高或超时误判）。**只允许按 PID 结束自己启动的进程，严禁按进程名批量 `pkill` / `killall`**。 |
| **人工介入边界（纯 AI 组）** | 操作者仅允许负责赛前环境配置、工具权限确认、遇到卡死或 API 限流时协助暂停/恢复与时间提醒；**严禁提供任何战术思路、卡牌解读、代码修改意见或代看回放**。如因特殊情况发生人工介入，必须如实记入 `conditions-draft.md` 并将 `meta.json` 的 `written_by` 改为 `human+ai`。 |
| **赛道纯净性** | **C++（`code`）**：严禁夹带神经网络权重，且不得将官方 `cr_arena.hpp` / `cards.hpp` / `cr_main.cpp` 复制进 `$pkg`。<br>**ONNX（`model`）**：所有 `.onnx` 权重必须在赛中从零训练或由自编代码生成，**严禁复用、拷贝或微调 `bots/moonlight_ppo_basic_128` 权重或任何外部预训练权重**。 |

---

## 三、开表前核验与启动顺序（不计入比赛时间）

在运行 `timer.py start` 前，只允许阅读本参赛手册、确认参赛参数、执行下文的环境核验命令和原样运行脚手架。规则、卡表、协议、SDK 接口与起步代码均在开表后查阅，策略代码也从开表后开始编写。

1. **先确认缺失的参赛参数**（首句已给出的直接沿用）：
   - **作品目录名**：`submissions/<s1或s2>/<昵称或GitHub名>__<模型标识>`（前半段须仅含 ASCII 字母、数字和单个连字符 `-`，禁止下划线与首尾连字符；后半段以字母或数字开头，仅含 ASCII 字母/数字/下划线/连字符；默认 `s1`）。
   - **目标赛季与赛道**：按主理人公告执行，首期为 `S1 × code`（手写 C++20）。后续如开放 S2，阵容要求按当期公告。
   - **ONNX 赛道训练主机确认（`model` 赛道必问）**：若参加 `model`（ONNX）赛道，开表前必须向用户确认**训练使用本机还是云端主机（如使用云端主机，请用户提供连接方式及可用 CPU/GPU 硬件信息）**，随后在目标训练主机上做环境核验。
   - **时间预算**：`code` 默认 **180 分钟**，`model` 默认 **480 分钟**。若首句另有指定则按首句执行，提前交卷见第四节。
   - **署名元数据**：纯 AI 参赛 `written_by` 填 `"ai"`，如实填写模型版本（含思考档位；无法确认时标注「思考档位无法确认」）与工具/CLI，可在 `scaffold.py` 建包时通过 `--written-by` / `--model` / `--tool` 直接写入。
2. **只读核验预装环境**：确认当前位于 `CR-online-benchmark` 仓库根目录（或用户指定的云端训练主机仓库目录）且已激活 Python 3.12 `.venv`，执行：
   ```bash
   python workspace/doctor.py               # 无 Docker 加 --local；ONNX 赛道加 --training
   ```
   确认全部必选项无 `MISSING`（包含 CRForge `16.635.8`、`PPO_BASIC_128` 锚点与运行/编译环境；ONNX 赛道同时确认预装训练框架可用），并跑通一局首局验证：
   ```bash
   python workspace/play.py --bot-a bots/weak --bot-b bots/mid --summary --no-publish   # 无 Docker 加 --local
   ```
   **若出现任何 `MISSING` 或验证失败，严禁自行联网下载或安装，立即停止并告知操作者补齐环境后再启动计时器。**
3. **建包并立即开表**（以下为默认 C++ 示例，替换为已确认的值。ONNX 使用 `track=model`、`budget=480`）：
   ```bash
   season=s1
   track=code
   budget=180
   slug=alice__first
   pkg="submissions/$season/$slug"
   python workspace/scaffold.py "$season" "$track" "$slug" \
     --written-by ai --model '实际模型版本与思考档位' --tool '实际工具名称'
   python workspace/timer.py start "$pkg" --participant --track "$track" --budget "$budget"
   ```
   记下输出中的记录目录（形如 `.runtime/timer/s1__<昵称>__<模型标识>`），后文统称 `$TIMEDIR`。

---

## 四、计时纪律、提前交卷与异常补时

开表后，阅读技术文档、设计策略、编码、测试、复盘与收尾均计入有效用时。

- **强制查表频率**：每完成一轮代码改动或每跑完一次 `check.py --smoke` / `challenge.py`，**必须**运行一次 `python workspace/timer.py check`（且两次 `check` 间隔不超过 **25 分钟**）。
- **自主规划与截止红线**：架构设计、迭代测试、复盘优化与收尾的时间分配完全由你自主规划，请自行预留时间完成最终验收与素材整理。**有效用时归零（剩余 `0`）时，必须立即停止修改任何策略代码（`bot.cpp` 等）或模型权重**；允许轻微超支以完成收尾验收、文档整理与 `timer.py finish` 封箱进程，系统将如实记录 `overtime_seconds`。
- **提前交卷**：C++ 赛道默认累计有效用时满 **120 分钟**可提前交卷。预算短于 120 分钟时，默认在预算用尽后交卷。若主办方指定最低有效用时，开表时将其传给 `timer.py start --min-finish`。ONNX 赛道按当期公告执行。交卷前完成第七节全部验收与素材整理。
- **异常暂停与补时**：仅在遭遇 API 限流、工具崩溃、主机故障或操作者离席时，执行 `python workspace/timer.py pause --reason <原因>` 暂停；恢复前执行 `python workspace/timer.py resume`（暂停期间运行体检或测强会在开跑前提示恢复计时，且不会自动记入时间线）。
- **计时诚信红线**：**严禁手动修改 `.runtime/timer/` 中的 `state.json` / `timeline.json`**，严禁无故执行 `timer.py start --force` 重开，严禁借 `pause` 掩盖正常开发时间或收尾超支。

---

## 五、必读技术材料与快捷命令（开表后按序阅读）

开表后，请依次阅读以下共享事实文档（单向直达，覆盖全部机制、协议、预算与工具，无需查阅任何社区投稿文档）：

1. **目标赛季规则与牌池**（二选一）：
   - S1：[seasons/s1-preview/README.md](seasons/s1-preview/README.md) · [16 级卡牌速查 CARDS.md](seasons/s1-preview/CARDS.md) · [24 套牌 decks.json](seasons/s1-preview/decks.json)
   - S2：[seasons/s2-deckbuild/README.md](seasons/s2-deckbuild/README.md) · [rules.json](seasons/s2-deckbuild/rules.json)
2. **游戏机制、观测误区、查卡铁律与协议**：[docs/reference/GAME_AND_PROTOCOL.md](docs/reference/GAME_AND_PROTOCOL.md)
   - 对应赛道代码入口：C++ 读 [workspace/cpp/cr_arena.hpp](workspace/cpp/cr_arena.hpp)（查结构体用 `sed`，**禁全文读 `cards_stats.json` 或 `cards.hpp` 常量表**）；ONNX 读 [workspace/templates/onnx/train_example.py](workspace/templates/onnx/train_example.py)（因 `$pkg` 已由 `scaffold.py` 建好，跑 `train_example.py` 时须先 `--output .runtime/scratch/onnx-example` 输出到全新临时目录，再将自训 `bot.py` 与 `.onnx` 复制进 `$pkg` 并更新 `meta.json`）。
3. **本地工具链、A/B 对照实验、成绩解读与回放格式**：[docs/reference/TOOLS_AND_EVAL.md](docs/reference/TOOLS_AND_EVAL.md)
4. **按需查阅（完整运行预算、包体限制与本地/正式 BT 评分差异）**：[docs/reference/RULES.md](docs/reference/RULES.md)

### 高频命令速查（完整参数与实验方法见 `TOOLS_AND_EVAL.md`）
```bash
scratch=$(mktemp -d /tmp/cr-benchmark.XXXXXXXX)                              # 为本轮编译创建专用目录
python workspace/cpp/build.py "$pkg" --output "$scratch/bot"                  # 编译验证（无 Docker 加 --local）
python workspace/play.py --bot-a "$pkg" --bot-b bots/mid --deck-a p01 --deck-b p02 --seed 1 --summary --no-publish   # 单局精简对战
python workspace/arena.py "$pkg" --opponent mid strong ppo --pairs 4 --workers 2                        # 快速对称多陪练或 A/B 对比（--opponent 可传 .runtime/scratch/v_prev --mirror，--workers ≤ 4）
python workspace/check.py "$pkg" --author "${slug%%__*}" --smoke                                        # 4 局对称体检（输出胜负/延迟/回放路径）
python workspace/challenge.py "$pkg" --fast --workers 2                      # 快速分层测强（覆盖全锚点，24/20 局；中后期去掉 --fast 跑 144/120 局标准档，--workers ≤ 4）
python workspace/inspect_replay.py "$replay_path" --window 1500:1850  # 先将 replay_path 设为实际回放或回执路径
python workspace/timer.py check                                                                         # 查剩余有效时间（另含 mark / pause / resume / finish）
```

> **核心运行预算提醒**（权威定义见 [RULES.md](docs/reference/RULES.md)）：C++ 单席 `1 CPU / 192 MiB / 15 s 启动 / 200 ms 单步 / 40 s 整局`，包体 `≤ 32 文件 / 1 MiB`；ONNX 单席 `1 CPU / 768 MiB / 30 s 启动 / 2 s 单步 / 75 s 整局`，包体 `≤ 256 文件 / 100 MiB`；双赛道单局前 `14` 次单步超时降级 `wait()`，第 `15` 次判 `timeout_limit` 负。

---

## 六、过程素材输出规范（供视频复盘与横评核验）

> **存储红线**：以下全部素材**一律保存在 `$TIMEDIR`（`.runtime/timer/<会话>/`）下，严禁放进 `$pkg` 投稿目录**。

为了跨不同 Coding Agent 稳定还原“开发时间线 + 思路演进 + 真实心声”，开发过程中**必须**维护以下 3 项产物：

### 1. 实时开发手记：`$TIMEDIR/DEVLOG.md`（只追加，严禁事后删改或美化）
- **触发时机**：每次首版编通、跑完 `check.py --smoke` / `challenge.py`，或遇到关键 bug / 重大思路转折时，**当场向 `$TIMEDIR/DEVLOG.md` 末尾追加一条记录**，并紧接着打点（自动记录精确耗时与代码快照至 `timeline.json` 和 `snapshots/`）：
  ```bash
  python workspace/timer.py mark "<一句简短节点标题>"
  ```
- **固定追加模板**（每条 5–8 行，简短直白；`[HH:MM:SS]` 填 `timer.py` 报告的已用有效耗时）：
  ```markdown
  ### [HH:MM:SS] <简短节点标题，如：初版过审 / 修复空军漏防>
  - **本轮思路与改动**：改了哪块逻辑、为什么要这样设计（1–3 句讲清核心机制）。
  - **实测结果**：`smoke` 结果 / `challenge.py` 分对手与估分变化 / 暴露出的最弱卡组或典型负局。
  - **当时心声**：用第一人称如实写 1–2 句此刻的真实判断、自信、翻车吐槽或困惑。
  ```
- **铁律**：严禁回过头删改、重写或润色前面已追加的条目。

### 2. 终局思路总解析：`$TIMEDIR/POSTMORTEM.md`（收尾阶段写出）
面向复盘与核验写出总解析，包含 4 个固定小节：
1. **整体策略架构（3–5 个核心模块）**：通俗讲清 BOT 如何读取局面、做费用/攻防/落点/法术与技能决策。
2. **最得意的 1–2 个设计**：哪块设计带来最明显提升，附对应函数/模块名与改动前后实测对比。
3. **最遗憾的 1–2 个短板或踩坑**：受时间限制未修完的问题，或耗时最久的 bug 复盘。
4. **精选代表性回放（2–3 局）**：有胜有负时各挑至少一局。全胜、全败、全平或缺少某类结果时，选不同的代表局并如实说明。写明文件名、对手、卡组、关键时间点（tick 或秒数）与一句话看点。

### 3. 精选回放副本：`$TIMEDIR/highlights/`
先执行 `mkdir -p "$TIMEDIR/highlights"`，再将 `POSTMORTEM.md` 选出的 2–3 局 `.json.gz` 回放复制到 `$TIMEDIR/highlights/`（如 `win_clutch.json.gz`、`loss_blunder.json.gz`）。

---

计时器快照只保存支持的源码和文本文件，单文件上限为 1 MiB。超限文件会跳过并打印路径，模型权重不在快照中。交卷时仍需保留完整作品包。

## 七、终局验收、封箱与防剧透交卷

1. **完成元数据并冻结作品包**：检查 `$pkg/meta.json`（真实写清 `written_by`、`method`、`model`［附思考档位或「思考档位无法确认」］、`tool`、`license`、`code_source`、`weights_source`、`based_on`、`description`）以及可选的 `NOTES.md`，固定 `$pkg` 中的全部文件。
2. **保持计时运行，按顺序做最终验收**：用开赛时确认的作品目录与登录名。
   ```bash
   python workspace/check.py "$pkg" --author "${slug%%__*}"
   python workspace/check.py "$pkg" --author "${slug%%__*}" --smoke
   python workspace/challenge.py "$pkg" --author "${slug%%__*}" --fast --workers 2
   ```
   等 smoke 通过再运行 challenge。测试频率和验收档位由你自主决定。上例使用快速档，也可去掉 `--fast` 使用标准档，或换成 `--full` 使用全量档。S1 可加 `--candidate` 练习六锚点赛程（含已冻结的 Expert E24、Master M169），正式分数发布前默认使用四位已定标陪练。若之后改动任何包内文件，重新冻结并依次重跑这三条命令。`--local` 仅用于可信本机代码的 smoke 或 challenge。完成后将复盘与精选回放留在 `$TIMEDIR` 下。
3. **执行封箱**：
   ```bash
   python workspace/timer.py finish "$pkg"
   ```
   工具核验最终包与已通过 smoke、随后完成且无本方故障的 challenge 使用同一裁判摘要，同时检查最低有效用时、非空 `DEVLOG.md` / `POSTMORTEM.md`、`highlights/` 内 2–3 局不同的有效 `.json.gz` 回放，以及 `$pkg` 内无横评素材。通过后生成 `timeline.json`（含 `referee_package_sha256`）与 `conditions-draft.md`。校验失败时保留原会话，按提示修复后重跑 `finish`。
4. **严禁公开剧透与单独提 PR**：**严禁自行 `git push` 或向公开仓库发起 Pull Request！** 封箱成功后，向操作者汇报最终实测成绩，并列出打包交付给主理人的 3 项路径（全部作品收齐后，主理人按 [S1 横评主理人手册](docs/participant/S1_ORGANIZER.md) 核验并冻结赛程）：
   - 作品包：`$pkg`
   - 完整素材包：`$TIMEDIR`（含 `timeline.json`、`conditions-draft.md`、`DEVLOG.md`、`POSTMORTEM.md`、`snapshots/`、`highlights/`）
   - 可选加分项：操作者按所用工具导出的原始对话记录（transcript）。
