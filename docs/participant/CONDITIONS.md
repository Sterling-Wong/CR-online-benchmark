# 限时横评条件记录与官方锚点复核

本文档面向**限时横评组织者与赛后归档人员**，用于统一记录每份候选 BOT 的评测条件，并在需要时复核各赛季官方锚点定标。收卷、赛程冻结、云端续跑和结果生成见 [S1 横评主理人手册](S1_ORGANIZER.md)。参赛 AI 模型在比赛过程中无需阅读本文件。

---

## 一、候选 BOT 横评条件记录模板

每份候选作品单独归档一份（运行 `python workspace/timer.py finish` 会自动在 `.runtime/timer/<会话>/conditions-draft.md` 生成草稿，补齐空白项后即可归档）。请同时保留统一开赛提示词原文、仓库 Git commit 与评测回执，供主理人收齐全部参赛作品后统一上传至 GitHub 云端对弈并归档全图 BT 定标依据。

| 条目 | 记录 |
| --- | --- |
| 作品、赛季及赛道 | |
| Git commit、提交包 SHA-256、裁判口径包 SHA-256、模型权重 SHA-256 | |
| 人工、AI 或人机协作（`written_by`），模型版本（含思考档位）与工具 | |
| 统一开赛提示词版本，允许查阅的本地材料范围 | |
| 预算时限、有效耗时、墙钟耗时、暂停记录与超时（`overtime_seconds`） | |
| 调用次数、Token 与算力预算（含并发 `--workers` 上限） | |
| 人工介入内容、次数与原因（纯 AI 组填“无”） | |
| 训练步数、算法、随机种子与硬件（ONNX 模型赛道） | |
| CRForge 版本、运行镜像与编译镜像摘要 | |
| 赛程与回执位置，完赛、超时与故障统计 | |
| 正式 BT 分与 95% Bootstrap 置信区间 | |
| 源码及权重许可、可公开资产位置 | |

---

## 二、首期大横评对局规则与赛场口径

### 1. 赛事定位与开放范围
- **社区榜前置大横评榜**：本轮大横评在社区公开榜开放前举行，汇聚 **约 10–20 位（十余位）** 参赛模型同场竞技，作为平台首批公开大模型横评基准。
- **本期开放赛道**：**首期为 S1 固定卡组 × 手写 C++20（`code`）赛道**。后续赛季、赛道与预算由当期主理人确定。

### 2. 统一收卷与 GitHub 云端对弈流程
1. **独立限时开发与本地封箱**：完成元数据并冻结包后，依次通过最终 smoke、完成至少一次有效快速档（标准档推荐），再执行 `timer.py finish`。按 [AGENT_PROMPT_PARTICIPANT.md](../../AGENT_PROMPT_PARTICIPANT.md) 把作品包 `$pkg` 与素材包 `$TIMEDIR` 交付主理人，由主理人统一上传。
2. **主理人收齐核验后统一上传 GitHub**：主理人收齐全部十余个参赛包，统一核验静态合规（`check.py`）、`referee_package_sha256` 与条件记录表后，**统一上传至 GitHub 触发云端并行分片隔离对弈**（锁定 CRForge `16.635.8`、`cr-benchmark-bot:s1` 运行镜像与 `cr-benchmark-compiler:s1` 编译镜像，采用线上正式种子段 `61001..2^31-1`，按 `match_id` 支持续跑）。
3. **正式对局赛程与全图算分**：
   - **对官方锚点**：每位参赛模型均与冻结的六个 S1 锚点（`weak`、`mid`、`strong`、`expert`、`master`、`PPO_BASIC_128`）完成同一套标准 S1 对称题库，每锚点 24 局，共 144 局。正式冻结以完整六锚点定标通过为前提。
   - **模型间 144 局/对全循环**：全部 N 位横评选手两两配对（共 `N(N-1)/2` 对），每对按 S1 标准对称 144 局题库交锋（**1 轮 24 套全镜像 48 局 + 4 轮跨卡组互换 96 局**，严格成对换牌换边，覆盖全 24 套主流卡组与 0/1 席位）；
   - **联合 BT 排位与产物**：将全部官方锚点对局、模型间全循环对局与官方锚点校准图共同纳入**全图联合 Bradley–Terry（BT）拟合**（锁定原版 `strong = 0`，强 10 倍 = `+400`，200 次分层 Bootstrap 95% CI），统一发布大横评总榜、模型间 `N × N` 互克矩阵与精选 2D 回放。

### 3. 赛场开发预算口径

组织者在开赛前选定同赛道统一的时长预算、硬件配置、最大并发度与练习种子段，并写入第一节条件表：

| 赛道 | 本期状态 | `timer.py` 默认预算 | 提前交卷 / 赛场口径说明 |
| --- | --- | --- | --- |
| **S1 手写 C++20（`code`）** | **本期开放** | `180 分钟`（3 小时） | 默认累计有效用时满 `120 分钟`可提前交卷，预算不足 `120 分钟`时默认用尽预算再交卷。交卷前须完成验收与素材整理。预算用尽后停改代码，允许轻微超支收尾并如实记录 `overtime_seconds` |
| **S2 决斗 / ONNX 模型（`model`）** | **本期暂缓** | `480 分钟`（8 小时，预留） | S2 横评与 ONNX 横评暂缓；后续重启 ONNX 横评时建议固定多核 CPU 与单卡 GPU，具体提前交卷口径按当期公告指定 |

- **限时计时器**：开赛使用 `timer.py start` 的 `--participant` 和主办方指定的 `--budget`。当期若另行指定提前交卷最低有效用时，同时传 `--min-finish`（分钟）。计时产物保存在 `.runtime/timer/<会话>/`，不进入投稿包。
- **对比说明**：社区普通公开投稿不强制要求计时，ONNX 社区投稿的离线训练时长不限（如实记录算力、步数与权重来源即可，推理阶段严格执行 [RULES.md](../reference/RULES.md) 预算）。

---

## 三、官方锚点定标与可复现核验

将通过体检的官方包登记在对应赛季的 `seasons/<season>/anchors.json`。S1 使用 24 套固定牌组，以原版 `strong = 0` 为基准。新陪练在 `anchors.candidate.json` 中登记。S2 同时评测官方五套决斗阵容和固定的四位 S1 跨季对手，沿用历史 weak 标尺。

复核 S1 六锚点候选定标使用标准托管运行器和锁定镜像，运行入口和补跑命令见 [S1 横评主理人手册](S1_ORGANIZER.md)。下列命令用于复核四锚点正式配置的裁判接口，也可切换 `season=s2-deckbuild` 复核 S2。

```bash
season=s1-preview
out="$PWD/.runtime/calibration/$season"
mkdir -p "$out"
python -m referee.anchors --season "$season" --workers 2 \
  --runtime "$out/ledger" --report "$out/report.json" --output "$out/anchors.json"
```

程序会自动校验赛程、包摘要、双席完赛与超时、决策 P95、对 PPO 战绩、相邻档位胜率与置信区间，全部通过后才写出冻结配置。在同一代码版本上复核拟合可直接重读原回执：

```bash
python -m referee.anchors --season "$season" --runtime "$out/ledger" \
  --from-manifest "$out/report.json" --output "$out/anchors.rechecked.json"
cmp "$out/anchors.json" "$out/anchors.rechecked.json"
```

默认通过 Docker 容器运行各席。仅对已审核的官方包，可加 `--local --container-compiler` 在宿主执行并用项目锁定的 GCC 镜像编译。对局环境、限时与编译器摘要均会写入回执，同一批次定标须保持配置一致。
