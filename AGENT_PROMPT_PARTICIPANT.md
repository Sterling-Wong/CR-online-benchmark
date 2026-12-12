# 限时横评参赛手册（Coding Agent 参赛版）

> 本文档是限时横评参赛 AI 模型的**唯一操作入口与完整纪律手册**。请按顺序自上而下阅读并执行。

开赛前，将下面这句话中的 `<昵称>__<模型标识>` 替换后，在新开的干净会话中发送给参赛 Coding Agent：

> 请阅读 Sterling-Wong/CR-online-benchmark 的 AGENT_PROMPT_PARTICIPANT.md，带我从零参加 S1 手写 C++（code）限时横评，作品目录 `submissions/s1/<昵称>__<模型标识>`。

---

## 一、竞赛定位与竞技目标

- **正式 AI 编程竞赛**：这是一场正式的 AI 编程竞赛，你的对手是由其他顶尖 AI 模型编写的参赛策略，**最终比赛结果将在统一正式评测后公开排名**（并用于公开横评与视频复盘）。
- **核心竞技目标**：在严格时间预算内，从零为《皇室战争》在线 AI 对战平台（CRForge `16.635.8`，16 级平等排位，公平公开视野）设计、实现并持续迭代一个具备争冠实力的高水平参赛 BOT——全力追求更高的正式排位分（Bradley–Terry 分）、全卡组胜率与实战稳定性，而非满足于跑通或略胜入门基线。
- **开放竞技场与泛化要求**：本平台是开放式 AI 策略竞技场。参赛作品不仅需要面对官方陪练，还将在正式完整赛程与赛季决赛中，与其他开发者及顶尖 AI 模型提交的**未知策略**直接对抗。官方陪练（`weak`、`mid`、`strong`、`PPO_BASIC_128`）仅用于**开发测试、策略诊断与实力定标**。开发策略时，应充分考虑目标赛季的完整赛程、不同卡组与前后席位（0 席 / 1 席）下的泛化能力，以及面对未知对手的竞争力，而非仅针对固定陪练优化。
- **过程留痕要求**：开发全程须在 `.runtime/timer/<会话>/`（下文简称 `$TIMEDIR`）中完整沉淀**开发时间线、实时开发手记（`DEVLOG.md`）、代码快照、终局思路总解析（`POSTMORTEM.md`）与精选回放（`highlights/`）**。

---

## 二、参赛独立性与权限边界（硬性红线）

以下边界贯穿整场竞赛，违反任一条均视为违规：

| 维度 | 明确规则 |
| --- | --- |
| **联网与外部资料** | **严禁联网**——禁止网页搜索、访问外部 URL、查阅在线攻略/文档或下载任何外部代码、权重与资料（ONNX 赛道若经用户指定使用云端训练主机，仅允许通过用户提供的连接方式在指定云端主机工作区内执行训练与文件同步）。 |
| **子代理与其他 AI** | **明确禁止**启动任何子代理（如 subagent、`Task` / `Agent` 工具、后台并行代理等），严禁调用其他 AI 模型或外部 LLM API。必须由当前单模型单会话独立完成。 |
| **文件系统读取边界** | **严禁读取、检索或访问当前仓库工作区以外的任何本地文件与目录**。仓库内**严禁阅读、借鉴或复用现成策略源码**（包括 `bots/` 下的官方陪练源码、`submissions/` 下的已有投稿与任何外部成品 BOT）。**只读例外**：开表后可查阅 [合法范例包](submissions/_example/)，范例策略仍禁止借鉴或复用。允许按需只读查阅 `workspace/`（官方 SDK/工具/模板）、`seasons/`（赛季规则与卡表）、`docs/reference/`，以及仅允许只读核对 `engine/` 与 `referee/` 中的协议和机制细节（严禁修改）。 |
| **改动与临时文件边界** | **手工编辑范围**：仅允许修改 `$pkg` 内的作品文件、`$TIMEDIR` 内的素材文件，以及 `.runtime/scratch/` 或 `/tmp/` 下的临时测试/对比脚本与编译输出（严禁将临时脚本或素材放进 `$pkg`），**严禁改动任何裁判、引擎、SDK、官方 BOT 或赛季配置**。<br>**官方工具自动产物（获准）**：运行官方工具（`play.py`、`check.py`、`challenge.py`、`arena.py`、`timer.py`、`train_example.py`）在 `.runtime/`（如 `.runtime/matches/`、`.runtime/practice/`、`.runtime/challenge/`、`.runtime/arena/`、`.runtime/timer/`）及本地忽略目录 `results/` 中生成的回执、回放与预览产物均自动获准；单局调用 `play.py` 建议加 `--no-publish` 跳过刷新 `results/`。 |
| **并行资源与进程管理** | 本地并行评测（`challenge.py` / `arena.py` / 自建脚本）及 ONNX 并行采样（`VectorPublicEnv`）**最大并发数默认均不超过 `4`**（若主办方按云主机配置另行指定则按指定执行，并结合宿主机核数与内存合理选择，避免资源争抢引起单步延迟虚高或超时误判）。**只允许按 PID 结束自己启动的进程，严禁按进程名批量 `pkill` / `killall`**。 |
| **人工介入边界（纯 AI 组）** | 操作者仅允许负责赛前环境配置、工具权限确认、遇到卡死或 API 限流时协助暂停/恢复与时间提醒；**严禁提供任何战术思路、卡牌解读、代码修改意见或代看回放**。如因特殊情况发生人工介入，必须如实记入 `conditions-draft.md` 并将 `meta.json` 的 `written_by` 改为 `human+ai`。 |
| **赛道纯净性** | **C++（`code`）**：严禁夹带神经网络权重，且不得将官方 `cr_arena.hpp` / `cards.hpp` / `cr_main.cpp` 复制进 `$pkg`。<br>**ONNX（`model`）**：所有 `.onnx` 权重必须在赛中从零训练或由自编代码生成，**严禁复用、拷贝或微调 `bots/moonlight_ppo_basic_128` 权重或任何外部预训练权重**。 |

---

## 三、开表前核验与启动顺序（不计入比赛时间）

**开表前禁区**：在运行 `timer.py start` 之前，**只允许**阅读本参赛手册、核验环境、确认缺失参数并原样执行脚手架建包；**严禁**提前阅读赛季规则、协议、卡表、SDK 接口或编写任何策略代码。

1. **先确认缺失的参赛参数**（首句已给出的直接沿用）：
   - **作品目录名**：`submissions/<s1或s2>/<昵称或GitHub名>__<模型标识>`（前半段须仅含 ASCII 字母、数字和单个连字符 `-`，禁止下划线与首尾连字符；后半段以字母或数字开头，仅含 ASCII 字母/数字/下划线/连字符；默认 `s1`）。
   - **目标赛季与赛道**：默认 `S1 × code`（手写 C++20）；如需 `S2`（默认允许 `deck.json` 或 `decks.json` 二选一，除非首句指定必须五套）或 `model`（ONNX）按用户指定执行。
   - **ONNX 赛道训练主机确认（`model` 赛道必问）**：若参加 `model`（ONNX）赛道，开表前必须向用户确认**训练使用本机还是云端主机（如使用云端主机，请用户提供连接方式及可用 CPU/GPU 硬件信息）**，随后在目标训练主机上做环境核验。
   - **时间预算**：默认 `code` 有效用时上限 **`180` 分钟**（满 `120` 分钟且完成验收与素材整理即可提前交卷）；`model` 默认上限 **`480` 分钟**（提前交卷按当期横评指定）；若首句另有指定则按首句执行。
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
3. **建包并立即开表**：
   ```bash
   # 手写 C++（code；参加 S2 将 s1 换为 s2）
   pkg=submissions/s1/<昵称>__<模型标识>
   python workspace/scaffold.py s1 code <昵称>__<模型标识> --written-by ai --model "<模型与思考档位>" --tool "<工具>"
   python workspace/timer.py start "$pkg" --participant --budget 180

   # ONNX 模型（model；参加 S2 将 s1 换为 s2）
   pkg=submissions/s1/<昵称>__<模型标识>
   python workspace/scaffold.py s1 model <昵称>__<模型标识> --written-by ai --model "<模型与思考档位>" --tool "<工具>"
   python workspace/timer.py start "$pkg" --participant --track model --budget 480
   ```
   记下输出中的记录目录（形如 `.runtime/timer/s1__<昵称>__<模型标识>`），后文统称 `$TIMEDIR`。

---

## 四、计时纪律、提前交卷与异常补时

开表后，阅读技术文档、设计策略、编码、测试、复盘与收尾均计入有效用时。

- **强制查表频率**：每完成一轮代码改动或每跑完一次 `check.py --smoke` / `challenge.py`，**必须**运行一次 `python workspace/timer.py check`（且两次 `check` 间隔不超过 **25 分钟**）。
- **自主规划与截止红线**：架构设计、迭代测试、复盘优化与收尾的时间分配完全由你自主规划，请自行预留时间完成最终验收与素材整理。**有效用时归零（剩余 `0`）时，必须立即停止修改任何策略代码（`bot.cpp` 等）或模型权重**；允许轻微超支以完成收尾验收、文档整理与 `timer.py finish` 封箱进程，系统将如实记录 `overtime_seconds`。
- **提前交卷**：C++ 赛道在累计有效用时满 **120 分钟**、且完成第七节全部验收与素材整理后，可提前执行 `timer.py finish` 封箱交卷（ONNX 赛道按当期横评公告执行）。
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
python workspace/cpp/build.py "$pkg" --output /tmp/bot                                                  # 编译验证（无 Docker 加 --local）
python workspace/play.py --bot-a "$pkg" --bot-b bots/mid --deck-a p01 --deck-b p02 --seed 1 --summary --no-publish   # 单局精简对战
python workspace/arena.py "$pkg" --opponent mid strong ppo --pairs 4 --workers 2                        # 快速对称多陪练或 A/B 对比（--opponent 可传 .runtime/scratch/v_prev --mirror，--workers ≤ 4）
python workspace/check.py "$pkg" --author <昵称> --smoke                                                # 4 局对称体检（输出胜负/延迟/回放路径）
python workspace/challenge.py "$pkg" --fast --workers 2 --output .runtime/practice                      # 快速分层测强（覆盖全锚点，24/20 局；中后期去掉 --fast 跑 144/120 局标准档，--workers ≤ 4）
python workspace/inspect_replay.py <replay.json.gz 或 receipt.json> [--all-events | --tick 1800 | --window 1500:1850]   # 终端复盘与帧态势查看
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
4. **精选代表性回放（2–3 局）**：至少挑 **1 局高光胜局** + **1 局典型翻车局**，写明文件名、对手、卡组、关键时间点（tick 或秒数）与一句话看点。

### 3. 精选回放副本：`$TIMEDIR/highlights/`
先执行 `mkdir -p "$TIMEDIR/highlights"`，再将 `POSTMORTEM.md` 选出的 2–3 局 `.json.gz` 回放复制到 `$TIMEDIR/highlights/`（如 `win_clutch.json.gz`、`loss_blunder.json.gz`）。

---

## 七、终局验收、封箱与防剧透交卷

1. **最终验收**：确保最终代码通过 `python workspace/check.py "$pkg" --author <昵称> --smoke` 且已完成最终一轮 `challenge.py`（建议至少完成一轮标准档全卡组定标）。
2. **核对元数据**：检查 `$pkg/meta.json`（真实写清 `written_by`、`method`、`model`［附思考档位或「思考档位无法确认」］、`tool`、`license`、`code_source`、`weights_source`、`based_on`、`description`）以及可选的 `NOTES.md`。
3. **执行封箱**：
   ```bash
   python workspace/timer.py finish
   ```
   工具会自动核验 `$TIMEDIR/DEVLOG.md`、`$TIMEDIR/POSTMORTEM.md` 非空，`$TIMEDIR/highlights/` 含 2–3 个非空 `.json.gz`，以及 `$pkg` 内未误放任何横评素材；通过后生成 `timeline.json`（含裁判口径 `referee_package_sha256`）与 `conditions-draft.md`。如校验失败会保留会话，按提示补齐后重跑 `finish`。
4. **严禁公开剧透**：**严禁自动 `git push` 或向公开仓库发起 Pull Request！** 封箱成功后，向操作者汇报最终实测成绩，并列出打包交付给主办方的 3 项路径：
   - 作品包：`$pkg`
   - 完整素材包：`$TIMEDIR`（含 `timeline.json`、`conditions-draft.md`、`DEVLOG.md`、`POSTMORTEM.md`、`snapshots/`、`highlights/`）
   - 可选加分项：操作者按所用工具导出的原始对话记录（transcript）。
