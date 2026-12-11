# 官方锚点横评条件模板

每个候选 BOT 单独记录一份。保留统一开赛提示词的原文、仓库提交和评测回执，作为后续离线全循环定标的依据。

| 条目 | 记录 |
| --- | --- |
| 作品、赛季及赛道 |  |
| Git commit、提交包 SHA-256、模型权重 SHA-256 |  |
| 人工、AI 或人机协作，模型版本与工具 |  |
| 统一开赛提示词版本，允许的本地材料 |  |
| 生成时限、调用次数、Token 与算力预算 |  |
| 人工介入内容、次数和原因 |  |
| 训练步数、算法、随机种子和硬件（模型赛道） |  |
| CRForge 版本、运行与编译镜像摘要 |  |
| 赛程与回执位置，完赛和故障统计 |  |
| BT 分和 95% Bootstrap 区间 |  |
| 源码及权重许可、可公开资产位置 |  |

## 专项横评的时间建议与官方计时器

组织者在开工前选定同赛道统一的时长、硬件和练习种子段，并记入上表。手写 C++ 横评建议 2–4 小时（`timer.py` 默认 180 分钟），涵盖阅读、实现、测强和迭代。ONNX 限时横评建议 8–16 小时（`timer.py` 默认 480 分钟），并固定多核 CPU 与一张 GPU；若只给 2–3 小时，可采用启发式教师采样、监督蒸馏和短周期微调。

限时横评统一使用 `workspace/timer.py` 记录有效开发时长与里程碑（所有记录保存在 `.runtime/timer/<会话>/`，不进入投稿包）：

```bash
python workspace/timer.py start submissions/s1/alice__first --budget 180
python workspace/timer.py check                    # 随时查余时与阶段提示（等价于 status）
python workspace/timer.py pause --reason rate_limit
python workspace/timer.py resume
python workspace/timer.py mark "首版跑通防守拉扯"
python workspace/timer.py finish                   # 导出 timeline.json 与 conditions-draft.md
```

计时运行期间，`check.py --smoke` 与 `challenge.py` 会自动追加成绩里程碑与代码快照，方便赛后核验、复盘及制作时间线展示。

社区 ONNX 投稿的离线训练时长不限，作者记录实际算力、训练步数和权重来源。正式评测按赛道执行 CPU 推理预算，模型包上限为 100 MiB。[正式赛制](RULES.md)

## 运行与复核

将已通过体检的官方包登记在对应赛季的 `anchors.json`。S1 使用 24 套固定牌组，S2 同时测试官方五套阵容之间的决斗，以及对 S1 守门员的跨季对局。两个赛季共同使用 S1 的 `weak = 0` 作为零点。

在仓库根目录运行下列命令。保留生成的回执目录与报告。调整赛季变量可用同一流程复核 S2。

```bash
season=s1-preview
out="$PWD/.runtime/calibration/$season"
mkdir -p "$out"
python -m referee.anchors --season "$season" --workers 2 \
  --runtime "$out/ledger" --report "$out/report.json" --output "$out/anchors.json"
```

程序核验赛程、包摘要、双席完赛与超时、决策 P95、对 PPO 的战绩、相邻档位胜率和置信区间。通过全部检查后才写出冻结配置。报告包含逐卡组战绩和每份回执的 SHA-256。在同一代码版本上重做核验与拟合可直接读取原回执。

```bash
python -m referee.anchors --season "$season" --runtime "$out/ledger" \
  --from-manifest "$out/report.json" --output "$out/anchors.rechecked.json"
cmp "$out/anchors.json" "$out/anchors.rechecked.json"
```

默认通过 Docker 运行每一席。仅对已审核的官方包，可添加 `--local --container-compiler` 在本机执行并用项目锁定的 GCC 镜像编译。对局环境、限时和编译器均会进入回执，同一批次需要采用一致配置。
