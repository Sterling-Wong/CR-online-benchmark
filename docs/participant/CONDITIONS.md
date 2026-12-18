# 限时横评条件记录与官方锚点复核

本文档面向**限时横评组织者与赛后归档人员**，用于统一记录每份候选 BOT 的评测条件，并在需要时复核各赛季官方锚点定标。参赛 AI 模型在比赛过程中无需阅读本文件。

---

## 一、候选 BOT 横评条件记录模板

主理人在开赛前为本届记录一次公共开发条件，保留实际发送的开场提示词原文。各作品的条件记录引用同一份公共记录，补充该作品自己的信息和实际差异。`python workspace/timer.py finish` 生成的 `.runtime/timer/<会话>/conditions-draft.md` 可作为逐人归档草稿。原始对话由主理人按所用工具手动导出。

### 参赛临时目录与启动检查

在每个选手的独立仓库根目录运行以下命令。启动脚本需要 Linux / WSL2、可用的用户和挂载命名空间，以及 util-linux。先检查环境，再通过同一个入口启动客户端。以 OpenCode 为例：

```bash
bash workspace/participant.sh python -B workspace/doctor.py --participant
bash workspace/participant.sh opencode
```

也可用 `bash workspace/participant.sh bash` 进入参赛终端，再从该终端启动客户端。脚本会为当前进程及其子进程屏蔽宿主机 `/tmp`，把 `TMPDIR`、`TMP`、`TEMP` 指向本仓库的 `.runtime/tmp/`，设置 `PYTHONDONTWRITEBYTECODE=1`。退出后普通终端不受影响。自建实验文件放在 `.runtime/scratch/`。

客户端需在同一进程树中执行工具。复用已运行的桌面应用或远程服务可能丢失隔离，须在 Agent 实际执行命令的终端再次通过横评自检。若失败，停止开赛并检查启动方式。此设置仅针对公共临时目录，不隔离用户主目录或其他工作区。

### 本届公共条件（主理人开赛前登记）

| 条目 | 记录 |
| --- | --- |
| 活动 ID、赛季及赛道、初始仓库 Git commit | |
| 开场提示词原文及版本、参赛手册版本、允许查阅的资料与网络权限 | |
| 时限、提前交卷规则、练习种子段、最大并发（`--workers`） | |
| 统一的调用次数或 Token 限额（如设定）、开发机 OS、CPU 与内存 | |
| CRForge 版本、运行镜像与编译镜像摘要 | |

### 每份作品的记录（随封箱材料归档）

| 条目 | 记录 |
| --- | --- |
| 公共条件记录 ID 或位置、作品名称与实际差异（无则写“无”） | |
| 提交包、裁判口径包和模型权重的 SHA-256（如适用）、源码与权重许可 | |
| 署名（`written_by`）、模型版本、思考档位、Agent 工具及版本 | |
| 有效耗时、墙钟耗时、暂停与超时（`overtime_seconds`）、人工介入内容和原因 | |
| 实际调用、Token 与算力用量（工具提供时记录）、ONNX 训练步数、算法、种子与硬件（如适用） | |
| 赛后归档的赛程与回执位置、完赛与故障统计、正式 BT 分与 95% 区间、授权公开资产位置 | |

---

## 二、首期大横评对局规则与赛场口径

### 1. 赛事定位与开放范围
- **社区榜前置大横评榜**：本轮大横评在社区公开榜开放前举行，首期预计 **9～10 位**参赛模型同场竞技，最终以冻结名单为准，作为平台首批公开大模型横评基准。
- **本期开放赛道**：**首期为 S1 固定卡组 × 手写 C++20（`code`）赛道**。后续赛季、赛道与预算由当期主理人确定。

### 2. 统一收卷与 GitHub 云端对弈流程

S1 横评事件 ID 在本地和云端使用同一规则。长度为 1–64 个字符，首字符为英文字母或数字，其余可用大小写英文字母、数字和连字符 `-`。

1. **独立限时开发与本地封箱**：完成元数据并冻结作品包，先通过最终 smoke，再自选档位完成一次无本方故障的 challenge，最后执行 `timer.py finish`。按 [AGENT_PROMPT_PARTICIPANT.md](../../AGENT_PROMPT_PARTICIPANT.md) 把作品包 `$pkg` 与素材包 `$TIMEDIR` 交付主理人，由主理人统一上传。
2. **主理人收齐核验后统一上传 GitHub**：主理人按当期名单收齐全部参赛包，统一核验静态合规（`check.py`）、`referee_package_sha256` 与条件记录表后，**统一上传至 GitHub 触发云端并行分片隔离对弈**（锁定 CRForge `16.635.8`、`cr-benchmark-bot:s1` 运行镜像与 `cr-benchmark-compiler:s1` 编译镜像，采用线上正式种子段 `61001..2^31-1`，按 `match_id` 支持续跑）。
3. **正式对局赛程与全图算分**：
   - **对官方锚点**：每位参赛模型均与冻结的六个 S1 锚点（`weak`、`mid`、`strong`、`expert`、`master`、`PPO_BASIC_128`）完成同一套标准 S1 对称题库，每锚点 24 局，共 144 局。收卷时核验六个官方包和定标回执摘要。
   - **模型间 144 局/对全循环**：全部 N 位横评选手两两配对（共 `N(N-1)/2` 对），每对按 S1 标准对称 144 局题库交锋（**1 轮 24 套全镜像 48 局 + 4 轮跨卡组互换 96 局**，严格成对换牌换边，覆盖全 24 套主流卡组与 0/1 席位）；
   - **联合 BT 排位与产物**：将全部官方锚点对局、模型间全循环对局与官方锚点校准图共同纳入**全图联合 Bradley–Terry（BT）拟合**（锁定原版 `strong = 0`，强 10 倍 = `+400`，200 次分层 Bootstrap 95% CI），统一发布大横评总榜、模型间 `N × N` 互克矩阵与精选 2D 回放。

4. **进入 S1 社区池**。主理人核验并发布首期正式作品及比赛回执。社区榜复用原有赛果，后续随社区对局更新，独立横评排名保持不变。

### 分批收卷与增量补赛

主理人可以按批次冻结名单。首批用 `plan --calibrated` 绑定已核验的云端环境，每片开赛时仍会实测并比对。后续批次保留原事件 ID 和全部原选手，在私有收卷目录中增加新条目。以下命令在仓库根目录执行，`COLLECTION` 指向扩充后的完整收卷目录，`cal` 指向已恢复的定标目录。

```bash
event=s1-cpp-first
stage=events/$event
next=$(mktemp -d)
python -m referee.s1_event plan --mode official --event "$event" --shards 20 \
  --extend "$stage/plan.json" --collection "$COLLECTION" --roster "$COLLECTION/roster.json" \
  --calibration "$cal/audit/report.json" --calibration-runtime "$cal/ledger" \
  --entrants "$stage/entrants" --output "$next/plan.json" &&
  cp "$next/plan.json" "$stage/plan.json"
```

计划只允许增加选手。工具按历次名单重建旧计划并核对摘要，原作品、对局、种子和环境均须保持一致。提交更新后的计划和作品包后，以 `official` 启动新批次。云端仅分配新增选手对锚点、对原选手和新增选手之间的比赛。跨批次无需填写 `resume`。同批次缺片仍按原提交和分片数续跑。

每批正式分片的 artifact 保留 30 天，须在到期前归档。解包后，用最新计划将各批次原始分片逐个导入同一本地账本。

```bash
python -m referee.s1_event import --plan "$stage/plan.json" --source "$shard_dir" --runtime "$ledger"
python -m referee.s1_event validate --plan "$stage/plan.json" --runtime "$ledger" --shards 20
```

`round_games` 是本批局数，`missing_shards` 只列本批缺片，`missing_previous` 是尚未收齐的历史局数。`missing` 为零后，用最新计划和完整账本在新目录执行 `publish`，统一重算 BT、区间和互克矩阵。归档沿用原始回执和回放。

### 首批引擎故障恢复

首批运行 [50223481582](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/50223481582) 的第 12 片第 417 局和第 16 片第 124 局在英雄离场后触发三连射侧箭异常。本地用原种子分别在 tick 2185 和 1595 复现。修订仅允许该技能已发射的中箭在射手离场后继续生成两支无存活射手的侧箭。其他弹体的检查保留。

修复计划的 `recovery` 记录原提交、运行号、环境、计划摘要和逐局回执摘要。原 14,151 局保留原始回执。新引擎只补 969 局，沿用原始卡组、种子和席位。跨提交恢复仅接受计划指定的源运行，逐字节核对旧计划，再核验每份回执。缺少已登记的回执时停止，避免重赛。最终用修复计划导入原 18 个完整分片和两个续跑分片，校验 15,120 局齐全后再发布。

### 3. 赛场开发预算口径

组织者在开赛前选定同赛道统一的时长预算、硬件配置、最大并发度与练习种子段，并写入第一节的公共条件记录。

| 赛道 | 本期状态 | `timer.py` 默认预算 | 提前交卷 / 赛场口径说明 |
| --- | --- | --- | --- |
| **S1 手写 C++20（`code`）** | **本期开放** | `180 分钟`（3 小时） | 默认累计有效用时满 `120 分钟`可提前交卷，预算不超过 `120 分钟`时默认不设最低用时。剩余有效时间归零前须完成验收、素材整理和封箱，归零后不得收尾 |
| **S2 决斗 / ONNX 模型（`model`）** | **本期暂缓** | `480 分钟`（8 小时，预留） | S2 横评与 ONNX 横评暂缓；后续重启 ONNX 横评时建议固定多核 CPU 与单卡 GPU，具体提前交卷口径按当期公告指定 |

- **限时计时器**：开赛使用 `timer.py start` 的 `--participant` 和主办方指定的 `--budget`。当期若另行指定提前交卷最低有效用时，同时传 `--min-finish`（分钟），须短于预算。计时产物保存在 `.runtime/timer/<会话>/`，不进入投稿包。
- **对比说明**：社区普通公开投稿不强制要求计时，ONNX 社区投稿的离线训练时长不限（如实记录算力、步数与权重来源即可，推理阶段严格执行 [RULES.md](../reference/RULES.md) 预算）。

---

## 三、官方锚点定标与可复现核验

S1 的[正式配置](../../seasons/s1-preview/anchors.json)记录六个包的 SHA-256、分数、区间、对阵统计和裁判环境。每对 600 局，共 9,000 局。以原版 Strong 为零点，200 分差对应约 76% 预期得分率。分差由所有配对的实际赛果联合拟合。

复核时使用本次定标的裁判提交、原始回执和官方包恢复账本并审计。回执完整性、运行环境、超时、故障和 C++ 决策 P95 属于发布检查。相邻难度、各牌组表现和对 PPO 得分率列在报告中，保留实际测量值。

S2 暂未开放。本地预览沿用原来的四个 S1 跨季对手、五套决斗阵容和历史 Weak 标尺。已有 S2 账本可在对应的冻结版本上复核。

```bash
out="$PWD/.runtime/calibration/s2-deckbuild"
python -m referee.anchors --season s2-deckbuild --runtime "$out/ledger" \
  --from-manifest "$out/report.json" --output "$out/anchors.rechecked.json"
cmp "$out/anchors.json" "$out/anchors.rechecked.json"
```
