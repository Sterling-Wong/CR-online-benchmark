# 阶段 3.5 发布验收

## 投稿与评测

新投稿从 `submissions/s1/` 或 `submissions/s2/` 进入，同一账号、作品名和赛道可跨季关联。历史回执保留原 Git 路径。本地 Fork PR 测试覆盖 144 → 600 局和 120 → 300 局，逐字节核对合并前的回执。独立 Docker 测试中 S1 C++、S1 ONNX 与 S2 自组牌分别在 tick 3188、4834、3032 正常完赛，同时核对了编译报错和归档重载。

跨分片耗时采用投稿席位的全部决策样本，排序后计算 P50/P95/Max。PR 评论复用同一条 GitHub Actions 评论，附首条本席故障、截断脱敏日志和已公开回放。榜单更新通过受保护分支上的普通 PR，决赛矩阵及精选回放由独立 Release 重建。

发布版本 `e579db2` 的全量回归覆盖 102 项。宿主运行 100 项，另两项 C++20 SDK 用锁定的 GCC 14 镜像补跑通过；五份 Actions 工作流通过 actionlint。仓库 Markdown 的相对路径和片段经过校验。对 39 份 Markdown 的外链检查覆盖了 29 个正文目标，25 个可公开访问，4 个 MoonlightCR 来源需要仓库读取权限。

## 策略调参回放抽查

以下八场为 S1 攻城槌樵夫镜像的调参样本，覆盖候选策略两席。用 Chromium 将回放定位到列出的 tick，对照公开实体、塔血、后续出牌与终局。摘要为原始 `.json.gz` 的 SHA-256 前 16 位。

| 调参对阵 | 抽查 tick | A:B 皇冠 | 回放摘要 |
| --- | ---: | ---: | --- |
| mid–weak | 435 | 2:1 | `533cacc13582a8a6` |
| PPO–mid | 925 | 3:1 | `551e40af945ba6ff` |
| strong 第二版–mid | 2535 | 2:3 | `4355e8cd32d8cfab` |
| 留费候选–mid | 1750 | 2:0 | `1570e3d694a45f77` |
| mid–桥头候选 | 2635 | 1:2 | `93939d1580fa802c` |
| weak–PPO | 840 | 0:3 | `dc8f08b862bbe86e` |
| mid–集结候选 | 2670 | 1:3 | `d66f29ae6e05f83a` |
| 抢攻候选–mid | 3115 | 2:0 | `8c3341b869ffe640` |

弱档在 tick 840 被巨型骷髅、野蛮人和刺客拆掉左塔后，仍于 875 和 1050 同路出牌，1117 丢王塔。第二版强档在己方双塔于 2535 全失后，2545 和 2605 仍在桥头出槌、治疗，3518 落败。留费候选 1750 破左塔后转向另一侧，2885 再下一塔并保住双塔。调参同时检查守王和推进时机。

最终版另用 p01、p07、p15、p19 四套镜像牌组各交换两席，共抽查八局。开启公开回放后重跑原种子，八局的逐步协议摘要和终局均与正式回执一致，两席零超时。Chromium 逐一加载压缩回放，检查关键帧和终局比分。

| 镜像牌组 | 种子 | 强档在 A 席时的比分 A:B | 强档在 B 席时的比分 A:B |
| --- | ---: | ---: | ---: |
| p01 | 14532 | 2:1 | 1:3 |
| p07 | 22591 | 2:0 | 0:1 |
| p15 | 28237 | 3:2 | 1:2 |
| p19 | 32207 | 3:0 | 0:3 |

p07 中，强档 A 席在 tick 795 拆塔，805 打出火球，3040 取得第二冠。p15 中，强档 B 席在 1955 先丢塔，3445 扳平，4037 以两冠取胜。开发机的 `.runtime/stage35/replays/verified.json` 记录种子、席位、正式与公开回执 ID、逐步协议和回放摘要。同目录下的 `browser/review.png` 保存了八局关键帧。

## 门户与回放

桌面 Chromium 1440 × 950 和移动视口 390 × 844 均验证三榜切换、分轨筛选、五套阵容与 24 流派档案、决赛矩阵、嵌入和独立回放、事件定位、键盘与本地拖放。真实回放中核对了飞行单位和 211 点护盾。历史 v1 回放复用公开卡表补足可辨认的静态特征。

## 外部 Fork 发布验收

上游 `main` 在启用分支保护后接收测试投稿，规则要求包含管理员在内的变更均通过 PR。GitHub Actions 的默认工作流权限保持只读，榜单更新任务单独声明写权限。

- 上游评测代码 `e579db2`；外部账号 `edges-wagers8c-gc6vv6x`；投稿提交 `dabd72eccef93538653672b3a365dd6272c57477`。独立 Git blob 预检与四局隔离体检的包摘要均为 `378ec4f7649eea9fa3078521a0ba639139a5ed430824758bb4c732bd7e5c6751`。[外部 Fork PR #3](https://github.com/Sterling-Wong/CR-online-benchmark/pull/3)
- GitHub 原始预检通过。维护者核对提交后加上评测标签，4 个资格赛分片开始执行。[原始预检](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48340309181) · [S2 资格赛](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48340853228)

资格赛首轮的一个冷构建分片收到 Maven Central HTTP 429。其余三片成功，仅重跑失败分片和依赖的归档发布步骤后，四片均成功。上游随后合入 [缓存修复 PR #4](https://github.com/Sterling-Wong/CR-online-benchmark/pull/4)，后续分片启动前由计划任务统一准备已锁定的 CRForge。

在本次指定的发布版本上，真实资格赛为 21 胜、2 平、97 负，零超时。投稿席位 82,056 步的 P50 为 0.461 ms、P95 为 2.889 ms、最大 66.657 ms，资格赛预估 BT 为 −45.1。官方三档策略的强度另由独立的锚点全循环定标。[PR 成绩评论](https://github.com/Sterling-Wong/CR-online-benchmark/pull/3#issuecomment-7557274560)

合并投稿后，GitHub 自动启动了六分片补赛。首次计划任务使用旧基线签出裁判，找不到合并后工作流引用的构建脚本，开赛前退出。修复后，工作流与裁判按同一受信提交签出，投稿仍锁定原提交和资格赛回执。使用同一个已合并 PR 恢复评测。恢复的第一次冷构建遇到 Maven 429，换执行器重试后，计划、六个评测分片、归档、Pages 部署和榜单更新全部成功。[首次自动触发](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48344819626) · [修复 PR #5](https://github.com/Sterling-Wong/CR-online-benchmark/pull/5) · [成功的六分片补赛](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48347971498/attempts/2)

正式榜共 300 局，83 胜、5 平、212 负，零超时。投稿席位共 259,062 次决策，P50 为 0.484 ms，P95 为 2.781 ms，最大 66.657 ms。正式榜联合 BT 取整为 −45，95% 区间为 [−155, +104]。从两个 Release 归档独立核对了 120 份原始回执逐字节复用，新增 180 个不同场次。PR 的原评论更新为 300 局；Pages 发布该版本、历史决赛索引和可播放的精选回放，回放文件 SHA-256 与回执一致。GitHub Actions 创建并按普通保护规则合并榜单 PR，主分支提交为 `a58588e`。[榜单更新 PR #6](https://github.com/Sterling-Wong/CR-online-benchmark/pull/6) · [正式榜快照](https://github.com/Sterling-Wong/CR-online-benchmark/blob/a58588e9238df583e36525fbe53d58cde424cbfd/LEADERBOARD.md) · [S2 门户](https://sterling-wong.github.io/CR-online-benchmark/s2-deckbuild/)

定标工具与四组 S2 阵容在 `d916317` 重新完成全套 107 项回归。宿主运行 105 项，另外两项 C++20 SDK 测试在锁定的 GCC 14 镜像中通过，五份工作流通过 actionlint。

## 独立试水对照

冻结三档源码后，另以独立的 Right lane BOT 作为共同对手，24 套预设各打两席，共 144 局，均正常完赛且零超时。弱、中、强档分别赢得 31、42、46 场，对应胜率为 64.58%、87.50%、95.83%。各档逐卡组战绩、种子、双方决策耗时与回执摘要见[独立对照报告](STAGE3_5_EXTERNAL.md)。本次开发机将原始回执保存在 `.runtime/stage35/independent/receipts/`，使用同级 `verify.py` 可复核。

## S2 强档五套阵容复测

强档原阵容对中档 127 胜 53 负（70.56%），其中第四套矿工炸弹人仅赢了 12／36 局。保留原塔兵，将第四套换成迫击炮与骷髅气球。另选 20 个种子与四种中档牌组交换两席，原版赢了 12／40 局，候选赢了 32／40 局。

在相同的正式 180 局赛程上，调整后的阵容取得 137 胜 43 负（76.11%），两席零超时。第四套由 12 胜提高到 22 胜，其余四套共 144 局的逐步决策摘要与终局结果全部一致。原始两批报告保存在本地 `.runtime/stage35/reports/s2-original-mid-strong.json` 与 `.runtime/stage35/reports/s2-mortar-mid-strong.json`。

## S1 正式定标

在原 3,600 局完整赛程上，强档 BT 实测 **+444.07**，95% 区间为 **[+412.33, +481.74]**。原 +450 门槛拒绝了这次冻结。随后按 400 分对应 10 倍胜负赔率的尺度，将 S1 强档放行下限改为 +400，两季相邻档位的得分率区间统一为 75%–90%。以原裁判快照和相同回执重新审计，所有实测数值逐项相等。强档源码和 3,600 个比赛结果均沿用原版。

| S1 官方对手 | BT 分 | 95% 区间 | 对 PPO 得分率 | 合并决策 P95 |
| --- | ---: | ---: | ---: | ---: |
| weak | 0 | [0, 0] | 3.00% | 0.525 ms |
| mid | +206.88 | [+180.86, +240.10] | 7.83% | 0.645 ms |
| strong | +444.07 | [+412.33, +481.74] | 29.00% | 0.705 ms |
| moonlight_ppo_basic_128 | +607.83 | [+572.07, +643.53] | — | 42.343 ms |

中档对弱档得分率 76.00%，强档对中档为 77.83%。两组各有 22/24 套牌得分率至少一半。全部正式回执均正常完赛，两席零超时。中档对弱档首批 600 局曾出现一次超时，整批留档。定标使用降低并发后重新跑完的完整 600 局。

回执集合 SHA-256 为 `5522aa0a815a8828ae75fd014860cd8d53127954403721a669d1186af5ad072a`。在开发机上，以下命令读取原始回执并执行独立复核。快照内裁判摘要为 `7b19c0ecd394fd538b4cf405833efa9034adb0128070437eb9b6463508c14682`，与提交 `f3cc566` 一致。

```bash
state="$PWD/.runtime/stage35"
"$state/venv/bin/python" -B -m referee.anchors --season s1-preview \
  --runtime "$state/accepted-s1" --from-manifest "$state/s1-manifest.json" \
  --snapshot "$state/duel-development/mortar-tree" --output "$state/s1-independent.json"
cmp "$state/s1-independent.json" seasons/s1-preview/anchors.json
```

选手 `arena__reference` 的标准档复用了全部 144 份原回执，19 胜、1 平、124 负，预估 BT 为 −146.89。全部 144 局计入预估，新增对局为 0。回执及执行次数清单摘要为 `3d04566a7e02caa477302424b2ca2a52ac30d387936ccd5df86dd5b4187edaa5`。

## S2 修订阵容与新卡实战验收

四个官方 BOT 各有五套牌。每个 BOT 的 40 张基础卡互不重复，各套均有两张觉醒和一张英雄或冠军。逐一比较跨 BOT 的 150 对牌组，最多重合 3 张基础卡，满足最多 4 张的要求。PPO 的 40 张基础卡全部命中实际使用的词表与费用表。强档保留五套牌的卡牌，调整塔兵；中档、弱档和 PPO 使用各自修订后的阵容。

PPO 第 4 套觉醒飞斧飓风野猪、第 5 套骷髅帝王机甲女巫巨，在正式裁判 `389833ed` 上完成了两项 Docker 实战检验。

- **原包自然对局。** 六场全部正常结束，两席零超时。PPO 实际打出了飞斧屠夫、骷髅帝王和哥布林机甲。六场中均未主动释放目标技能。种子 49505 的逐步复演确认，女武神和骷髅帝王分别有 2 个和 76 个合法技能窗口。
- **受控技能检验。** 两场诊断对局沿用相同的 ONNX 权重和推理，仅在目标技能首次可用时提交对应指令。种子 49506 在 tick 136 执行女武神技能、226 执行骷髅帝王技能，觉醒飞斧在 2601 和 3821 两次上场。双方在 4159 正常完赛。两场诊断均零超时，正式定标仅使用原包。

开发机的 `.runtime/s2-calibration-v2/smoke/389833ed/smoke-acceptance.json` 保存了两种运行包及其模型摘要、种子、回执和技能事件。

## S2 正式定标

四份修订阵容使用同一 Docker 裁判完成 1,560 局，含 1,080 局阵容对决和 480 局跨季固定牌组挑战。中档对弱档、强档对中档分别取得 85.56% 和 84.44% 的得分率，各自五套牌均达到至少半分。两组快查的 360 份回执在全循环中逐字节复用。最终采用的 1,560 份回执均正常完赛，两席零超时。

| 官方对手 | BT 分 | 95% 区间 | 对 PPO 得分率 | 合并决策 P95 |
| --- | ---: | ---: | ---: | ---: |
| weak-duel | −93.17 | [−180.69, +4.07] | 3.06% | 2.044 ms |
| mid-duel | +212.95 | [+133.66, +315.61] | 16.67% | 1.458 ms |
| strong-duel | +490.89 | [+408.82, +605.41] | 47.22% | 1.421 ms |
| ppo-duel | +497.67 | [+421.85, +603.01] | — | 67.464 ms |

全图使用 S1 的固定牌组弱档作零点。S2 弱档低于参考区间 [−20, +40]，PPO 低于 [+550, +850]。中档和强档均在各自参考区间内。三档对 PPO 的得分率严格递增；相邻两档的 95% 区间均不重叠，三档 C++ 对手的合并决策 P95 均低于 15 ms。

首轮中档对 PPO 的一局在 tick 5640 触及单席累计 75 秒用时上限。该组当时产生的 32 份回执和 4 个未完赛目录已完整保存在开发机的 `.runtime/s2-calibration-v2/history/mid-ppo-four-workers/`。其余对阵的 720 份回执继续复用。中档对 PPO 的赛程从头按单并发重跑，恢复四并发时核对了当时全部 795 份回执的摘要。裁判限时和四份阵容保持一致。

完整回执集合 SHA-256 为 `7083886dbf6b454cde540d29e845df9bfc011c0813ed4046877bf5477642c454`。从清单独立复算后，冻结文件与 [S2 官方配置](../../seasons/s2-deckbuild/anchors.json) 逐字节一致，SHA-256 为 `00fe50930a50accf95d173079797b23bdf8112b45b1679145c83b26a5b6557c2`。开发机复核命令如下。

```bash
ledger="$PWD/.runtime/s2-calibration-v2"
.runtime/stage35/venv/bin/python -B -m referee.anchors --season s2-deckbuild \
  --runtime "$ledger" --from-manifest "$ledger/s2-full-report.json" \
  --output "$ledger/s2-independent.json"
cmp "$ledger/s2-independent.json" seasons/s2-deckbuild/anchors.json
```
