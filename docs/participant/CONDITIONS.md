# 限时横评条件记录与官方锚点复核

本文档面向**限时横评组织者与赛后归档人员**，用于统一记录每份候选 BOT 的评测条件，并在需要时复核各赛季官方锚点定标。参赛 AI 模型在比赛过程中无需阅读本文件。

---

## 一、候选 BOT 横评条件记录模板

每份候选作品单独归档一份（运行 `python workspace/timer.py finish` 会自动在 `.runtime/timer/<会话>/conditions-draft.md` 生成草稿，补齐空白项后即可归档）。请同时保留统一开赛提示词原文、仓库 Git commit 与评测回执，作为离线全循环定标依据。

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

## 二、专项横评赛场口径参考

组织者在开赛前选定同赛道统一的时长预算、硬件配置、最大并发度与练习种子段，并写入上表：

| 赛道 | `timer.py` 默认预算 | 提前交卷 / 赛场口径说明 |
| --- | --- | --- |
| **手写 C++20（`code`）** | `180 分钟`（3 小时） | 累计有效用时满 `120 分钟` 且完成验收与素材整理即可提前交卷；超时归零后停改代码，允许轻微超支收尾并如实记录 `overtime_seconds` |
| **ONNX 模型（`model`）** | `480 分钟`（8 小时） | 建议固定多核 CPU 与单卡 GPU；若压缩为短时横评，允许教师采样/蒸馏加短周期微调；具体提前交卷口径按当期公告指定 |

- **限时计时器**：所有限时横评统一使用 `python workspace/timer.py start "$pkg" --participant --budget <分钟>` 计时（详见 [AGENT_PROMPT_PARTICIPANT.md](../../AGENT_PROMPT_PARTICIPANT.md)），产物统一保存在 `.runtime/timer/<会话>/`，不进入投稿包。
- **对比说明**：社区普通公开投稿不强制要求计时，ONNX 社区投稿的离线训练时长不限（如实记录算力、步数与权重来源即可，推理阶段严格执行 [RULES.md](../reference/RULES.md) 预算）。

---

## 三、官方锚点定标与可复现核验

将通过体检的官方包登记在对应赛季的 `seasons/<season>/anchors.json`。S1 使用 24 套固定牌组，S2 同时评测官方五套决斗阵容及对 S1 守门员的跨季对局；两季共用 S1 的 `weak = 0` 作为零点。

在仓库根目录执行以下命令重跑定标，保留生成的回执目录与报告（切换 `season=s2-deckbuild` 可按同样流程复核 S2）：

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
