# 赛季循环决赛

S1 固定卡组榜取 8 个已归档的排名版本，每对按标准 144 局题库对战，总计 4,032 局。S2 决斗榜取 12 个已归档的排名版本，每对按赛事种子将 5 个阵容槽一一配对，每组互换 A/B 席，总计 660 局。两季都从已验证正式榜读取实际的 PR commit 和投稿内容摘要。在现行榜人数不足时，计划会记录跳过原因。

在仓库根目录使用下列命令。把 `CR_BENCH_RUNTIME` 指向已还原完整 Release 归档的台账。对局需要 README 中锁定的 CRForge、评测与编译镜像。

```bash
export CR_BENCH_RUNTIME="$PWD/.runtime/ranked"
event=.runtime/finals-2026-12-s2
python -m referee.finals plan --season s2-deckbuild --event 2026-12 --output "$event/plan.json"
python -m referee.finals evaluate --plan "$event/plan.json" --runtime "$event/ledger" --workers 2
python -m referee.finals publish --plan "$event/plan.json" --runtime "$event/ledger" --output "$event/site"
```

同一赛事保留原计划。重跑评测时按场次回执续跑。机器之间可按 `--shard 0/6` 至 `--shard 5/6` 分配赛程，把各机器 `ledger/matches/` 下的 `receipt.json` 和公开 `replay.json.gz` 合入同一台账后发布。

发布目录包含胜／负／平矩阵、逐局回执和每个对阵首组的公开回放。直接浏览 `index.html` 可查看矩阵，通过静态 HTTP 服务打开页面可播放回放。数据同时写到 `matrix.json`。赛季循环决赛使用独立台账，常规排行分数沿用正式档成绩。

线上完成一场赛事后，工作流将冻结的赛程、回执和公开回放归档到 `cr-benchmark-finals-v1` Release。每次 Pages 刷新从这些数据重新渲染 `finals/<season>/<event>/`。历届赛事按季列在 `finals/index.html`；没有已完赛赛事时，索引显示空状态。
