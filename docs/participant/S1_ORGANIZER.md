# S1 C++ 独立横评操作手册

在仓库根目录使用 Python 3.12。六锚点横评以原版 strong 为零点。官方陪练包含 Expert E24 和 Master M169，见 [S1 正式定标结果](../../seasons/s1-preview/README.md)。社区天梯、赛季前八决赛各有自己的入口。

## 试战和进度

开发分支可以从默认分支已登记的手动工作流进入独立横评。独立工作流登记后也可直接触发。以下 Bash 命令只用仓库自有测试包。

```bash
repo=Sterling-Wong/CR-online-benchmark
ref=main
dispatch() { gh workflow run preview.yml -R "$repo" --ref "$ref" -f s1_settings="$1"; }
dispatch '{"mode":"pilot","event":"s1-cpp-pilot-v1","workers":2}'
gh run list -R "$repo" --workflow preview.yml --branch "$ref" --limit 3
# 将 RUN_ID 填为上一步返回的运行号
gh run watch "$RUN_ID" -R "$repo" --interval 15
```

首批有四组新陪练试战，每组各取一对镜像和一对跨卡组，共 16 局。另有独立的 14 局冒烟，先跑两局，再重启裁判、复用已封存回执，最后核验战绩和回放。运行页显示正在执行的配对。任务日志给出开局编号、用时、进程峰值 RSS 和压缩回执字节数。选取分片大小时按最慢对阵实测速率预留环境准备与上传时间，每片上限 345 分钟，最多 4 个 worker。大批次之前先用少量分片复测速率。

```bash
dispatch '{"mode":"pair","event":"tune-v2","pair":"strong/expert","workers":2}'
# 登记独立工作流之后的等价入口
gh workflow run s1-benchmark.yml -R "$repo" --ref "$ref" \
  -f settings='{"mode":"pair","event":"tune-v2","pair":"expert/master"}'
```

使用公开仓库的标准 GitHub-hosted `ubuntu-24.04` x64。首批试战的压缩证据保存在作业日志中，每片最多 8 MiB，不占用 artifact 配额。其余模式可指定 `"storage":"log"`。使用 `"storage":"artifact"` 前，核实账户共享免费余量，并用试战包大小估算这一轮占用。artifact 保留两天，请及时下载归档。[GitHub Actions 计费说明](https://docs.github.com/en/billing/concepts/product-billing/github-actions)

```bash
event=s1-cpp-pilot-v1
label=expert-master
name=s1-$event-$label-0-of-1
out=.runtime/s1-evidence/$RUN_ID/$name
mkdir -p "$out"
GH_TOKEN="$(gh auth token)" PYTHONPATH=.github/scripts python - "$repo" "$RUN_ID" "$label" "$out" <<'PY'
from pathlib import Path
import sys
from s1_actions import download_job_log, run_jobs

repo, run, label, out = sys.argv[1:]
job, _ = run_jobs(repo, run)[f"{label} · 0/1"]
download_job_log(repo, job, Path(out) / "job.log")
PY
python workspace/s1_evidence.py "$name" "$out/evidence.tar.gz" < "$out/job.log"
tar -xzf "$out/evidence.tar.gz" -C "$out"
```

上例只下载单个作业的日志，避免大矩阵整批取回失败。多分片任务请同步修改证据名称中的 `0-of-1` 和作业名称中的 `0/1`。冒烟证据的 label 为 `smoke`。若使用 artifact，改为 `gh run download "$RUN_ID" -R "$repo" -n "$name" -D "$out"`，再解压。每片仅包含已校验回执、指定回放和相应报告或计划。

## 历史调优记录与跨牌组对照

以下记录用于复查研发过程。正式版本和当前评分见下文的六锚点定标。

首批云端试战使用提交 `894042e`。Expert 对 Strong 为 3 胜 1 负，Expert 与 Master 各胜 2 局，两者对 PPO 均为 0 胜 4 负。这 16 局中两档候选 BOT 均无故障、无超时。14 局独立横评冒烟复用了已封存的前两局，补齐其余 12 局，成功重建矩阵和两份回放。[首批完整运行](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48936491311)

首批四局试战在两名 worker 上用时 30–67 秒，每组压缩证据约 0.14–0.25 MiB。复查失局后，修正了野蛮人滚桶的前向命中范围，以及 Master 在加时弱塔濒危时对另一侧后排重型投入的估值。要验证实际收益，标准调优档每组使用同一套 144 局开局，覆盖全部 24 套牌，使用双席和预留调优种子。它允许对照同一仓库中指定提交的历史 Expert、Master；代码保持独立包身份。

```bash
dispatch '{"mode":"study","event":"s1-cpp-strength-v4","shards":4,"workers":2,"baseline_commit":"35c383382cdddd9b50b5bd6a0910f10d5612eef9","storage":"log"}'
```

v2 对照运行了 6 组，共 864 局。v3 加入 Strong 对 PPO，完成 7 组 1,008 局。Expert 和 Master 分别以 86 胜 58 负、87 胜 57 负领先各自的 v2。但 Expert 对 Strong 只有 42.71%，Master 对 Expert 为 60.42%，两档都低于相邻档 75% 的下限。[v3 云端成绩](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48940943479)

v4 在新开局上加入旧 Expert、旧 Master 对同一 PPO 的两组对照，并直接测量 Master 对 Strong 的表现。指定历史基线时共有 10 组，每组 144 局，可比较相同开局、相同物理席位上的版本收益。将上例的事件和基线提交分别改为本次事件 ID 和待比较的旧版提交。指定 `"only":[0]` 可先筛选每组 36 局，共 360 局。省略 `only` 会运行完整的 1,440 局。汇总包中的 `ppo-revision-comparison.json` 给出两次版本对同一 PPO 的得分率差值，按镜像和跨卡组分层、整对换边抽样计算 95% 区间。

v4 已完成 1,440 局，零故障、零超时。Expert 对 Strong 为 68/144（47.22%），Master 对 Expert 为 90/144（62.50%）。对同一个 PPO、同一批开局，Expert 比 v3 多赢 4 局，Master 少赢 3 局，两组版本差的配对 95% 区间均跨过零。两档仍需在独立开局上改善。[v4 云端成绩](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48943476797)

每个工作流最多并发 16 台免费标准运行器，实际启动数取决于账户当时的可用配额。每次运行的 Actions 摘要列出各组胜平负、已有样本中得分率达五成的卡组数、两席决策 P95、故障和超时。单独复验某一组可用 `"mode":"pair","pair":"master_previous/master","suite":"standard"` 并填写同一事件、分片总数、基线提交。回收总报告时向 `workspace/s1_evidence.py` 传入 `s1-<event>-reports`。各组原始回执和精选回放仍可按分片取回。三人彩排另行调度，使用不同的事件 ID 和题库。

### 本地小批次迭代

本轮维护者调优使用本机锁定的 CRForge、BOT 运行镜像和编译镜像。先把待测版本和对手保存为独立目录，确保同一批次读到同一份源码。从仓库根目录运行以下命令，`crforge` 目录及两份镜像的准备方式见仓库 README。

```bash
python -m workspace.s1_local_study --candidate /path/to/frozen-expert \
  --opponent bots/strong --split train --pairs 4 --workers 2 \
  --runtime .runtime/s1-local --output .runtime/s1-local/expert-train.json
```

每个开局固定物理席位的卡组和种子，交换双方打两局。`--pairs 4` 对一个对手为 8 局，同时传两个 `--opponent` 为 16 局。对同一迭代的各版本保持开局与对手顺序一致。先用 `train` 改策略，再用 `validation` 选版本，冻结后才打开 `holdout`。三段种子互斥，`--offset` 可以选择同段的下一批。换一轮实验时，`--series 1` 至 `--series 36` 分别提供新的配对开局，默认值 0 可复现首轮实验。结果文件给出软件包摘要、每局回执、双方超时、胜平负和决策 P95；计时来自本机 Docker。正式强度门槛使用独立云端赛程。

本次本地复验中，Master 把公开的快攻牌分别放在左右路推演，再比较当前出牌和下一步。冻结版在留出开局对 Strong 为 7/16，与 v4 持平；对 PPO 为 8/16，v4 为 7/16。32 局有 4 局负转胜、3 局胜转负，决策 P95 为 2.879 ms。这个版本作为后续本地基线。

Expert 两轮分别冻结了按已有守军补防、按投射物飞行时间预估命中的版本。第一轮留出比分为 9/32，同题 v4 为 12/32。第二轮使用新种子，留出比分为 7/32，同题 v4 为 8/32。保留 v4 Expert。完整的 47 个本地批次、软件包、回执与精选对局复盘存放在维护者工作区的 `.runtime/s1-evidence/s1-local-v5/`。

随后用 16 台标准运行器将 Master C 对 PPO 扩大至 144 局。在完全匹配 v4 的开局上，C 得 39 胜，v4 得 47 胜，10 局改善、18 局退步，得分率差的配对 95% 区间为 −12.50 至 +1.39 个百分点。C 未复现本地收益，后续候选继续对照 v4。[云端配对复验](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48951068477)

### v6 云端对照与回退

[试战](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48954431200)和[六组调优](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48954666239)测试的是 `de5892c`。复用 v4 开局，每组 144 局，5 片，每机最多 4 个 worker。Expert 改为单一决策周期并在接近满费时立即评估。对 PPO 从 31 胜升至 43 胜，对 Strong 从 68 胜降至 49 胜（33 局胜转负，14 局负转胜）。按相邻档目标恢复此前的 Expert，保留实验提交供复核。

Master 区分模拟终局与场面得分，修正应对单位出现时机，仅在能构造可信快攻应对时使用两步搜索。对 Strong 为 72 胜，对 PPO 为 50 胜（v4 为 47，v5 为 39），暂留作开发候选。Master 对实验版 Expert 的 88 胜不能代表回退后的对阵。Strong 对 PPO 仍为 40 胜。Master 对 PPO 记录 1 次超时，下次先用 2 个 worker 复查。强度和稳定性均未通过发布验收。

## 六锚点定标

### 恢复正式校准证据

在包含当前 S1 六锚点配置的仓库根目录恢复[正式校准证据包](https://github.com/Sterling-Wong/CR-online-benchmark/releases/tag/s1-anchors-e24-m169-v1)。先按仓库首页准备好 PPO 权重和 Python 3.12。使用新的目录，避免混入其他批次。

```bash
cal=$(mktemp -d)
gh release download s1-anchors-e24-m169-v1 -R Sterling-Wong/CR-online-benchmark \
  -p s1-calibration.tar.gz -p SHA256SUMS -D "$cal"
(cd "$cal" && sha256sum -c SHA256SUMS && tar -xzf s1-calibration.tar.gz)
python -B - "$cal" <<'PY'
import sys
from pathlib import Path
import json
from referee import anchors, evaluate, s1_event_plan
root = Path(sys.argv[1])
config = anchors.load_anchors()
archived = json.loads((root / "audit/anchors.json").read_bytes())
archived["calibration_amendment"]["event_referee_sha256"] = evaluate.source_hash()
if config != archived:
    raise ValueError("当前配置与校准归档或横评源码不一致")
evidence, games = s1_event_plan.calibration(config, root / "audit/report.json", root / "ledger")
print(evidence, len(games))
PY
```

输出应为 `audited` 和 9,000 局。保留 `$cal` 变量，后面的正式横评和社区归档都可复用这个目录。

本次使用[原裁判快照](https://github.com/Sterling-Wong/CR-online-benchmark/commit/17f0eed810feab9c0f73e99099a97d27b6bcc8c9)、64 片、每片 2 个 worker。[首轮](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/49187518689)第 35 片在 Strong 对 Expert 的 `p13/p22` 发生引擎异常。[续跑](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/49197644312)再次在同一局中止。本地复现显示，CRForge 在第 2968 tick 无法处理施放者离场后的英雄三连射。

[赛程修订](https://github.com/Sterling-Wong/CR-online-benchmark/commit/6083ba8abc174a79b6cc5ae8bcdb69c406c123a1)只涉及 `s1-preview-pr-cross-18-07` 的 Strong / Expert 换边两局。保留卡组和物理席位，原种子 `46847` 顺延到本轮未占用的首个种子 `46848`。原组已完成的一局单独存放在证据包的 `retired/`，不计分。[补跑](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/49198789054)包括替补两局和其余未开局的 40 局，合并保留的 8,958 局后重新核对全部输入。引擎和 BOT 保持原版，此异常仍可能在其他对局中触发。

`anchors.json` 中的 `calibration_amendment` 分别锁定回执源码和后续横评源码。原始回执始终使用原裁判摘要。校准发布时，横评源码已包含赛程修订与版本核对。之后调整 S2 投稿状态和总榜算法，更新了横评源码摘要。上方命令只允许归档配置中的 `event_referee_sha256` 更新为当前源码的实测摘要，其他字段须与归档完全一致。可在完整 Git 仓库的根目录复算这一版定标文件，保留上述 `$cal` 目录，并在临时目录恢复包含原分数和赛程修订的定标配置。

```bash
verify=$(mktemp -d)
mkdir "$verify/snapshot" "$verify/auditor"
git archive 17f0eed810feab9c0f73e99099a97d27b6bcc8c9 engine referee workspace/cpp workspace/sdk seasons/s1-preview |
  tar -xf - -C "$verify/snapshot"
git archive c38c86d6c19ddfe78376601233b31d467182e128 | tar -xf - -C "$verify/auditor"
cp -R bots/moonlight_ppo_basic_128/model "$verify/auditor/bots/moonlight_ppo_basic_128/"
(cd "$verify/auditor" && python -B -m referee.anchors --candidate \
  --snapshot "$verify/snapshot" --from-manifest "$cal/audit/manifest.json" \
  --runtime "$cal/ledger" --report "$verify/report.json" --output "$verify/anchors.json")
cmp "$verify/anchors.json" "$cal/audit/anchors.json"
cmp "$verify/report.json" "$cal/audit/report.json"
```

### 组织新一轮校准

每对 600 局，共 15 对。历史 3,600 局仅用于版本对比。调优种子为 1–10000，最终定标沿用独立练习种子，正式横评在收卷后使用线上种子。以下分片数仅为命令示例，须按首批实测速率和压缩体积调整。

```bash
dispatch '{"mode":"calibration","event":"cal-v1","shards":120,"only":[0],"storage":"log"}'
# 测速后按相同分片总数调度其余编号。only 可以含多个互异编号。
dispatch '{"mode":"calibration","event":"cal-v1","shards":120,"only":[1,2,3],"storage":"log"}'
```

把各分片的 `evidence.tar.gz` 分别下载、解压到独立目录。按相同源码版本执行下列合并和复核。合并遇到同局冲突即停止，审计核对 9,000 局的输入、对手、种子、包和环境，重新拟合 200 次 Bootstrap。回执须完整覆盖原赛程，所有对局使用同一套锁定环境。任一 BOT 故障、决策超时、C++ 档位的决策 P95 达到 15 ms 或 Strong 零点异常均会阻止发布。`difficulty_notes` 单列相邻档得分率、区间重叠、分差、各卡组表现和对 PPO 表现偏离目标的情况。

```bash
cal=.runtime/s1-calibration
for shard_dir in "$cal"/incoming/*; do
  python -m referee.s1_cloud copy --runtime "$shard_dir" --output "$cal/ledger"
done
python -m referee.s1_cloud audit --runtime "$cal/ledger" --output "$cal/audit"
```

只有通过完整性与运行检查，`audit/anchors.json` 才能作为 `seasons/s1-preview/anchors.json` 的下一版正式配置。保留 `audit/report.json`、`audit/manifest.json` 和 `ledger/`，供正式横评冻结及赛后复核。归档后移除本轮 `anchors.candidate.json`，常规测强、彩排和正式横评都读取六个冻结包。复算本轮发布文件请使用上方的双版本复核命令。新批次应单独冻结输入，按新批次实际使用的裁判更新摘要。历史 weak 零点配置存放在 [anchors.v1-weak.json](../../seasons/s1-preview/anchors.v1-weak.json)。

## 三人彩排与正式收卷

先预览三份自有测试包的赛程。三人含 432 局对锚点和 432 局互打，共 864 局。12 人和 16 人分别为 11,232 和 19,584 局。每对选手互打 144 局，对锚点则每人总共 144 局。所有双局固定物理席位的卡组和种子，交换选手。

```bash
python -m referee.s1_event plan --event rehearsal-v1 --mode rehearsal --shards 8 \
  --output .runtime/s1-rehearsal/preview.json
dispatch '{"mode":"rehearsal","event":"rehearsal-v1","shards":8,"storage":"log"}'
```

正式收卷时，参赛者按当期规定开表并使用 `timer.py start --participant`。主理人在私有收卷目录逐项填写[名单示例](../../seasons/s1-preview/event-roster.example.json)，将每份作品、真实时间线及其相邻素材置于名单所指位置。作品 ID 唯一，模型名可以重复。下例使用同一裁判版本的云端绑定计划提供环境证据；正式赛季配置须已发布六锚点定标。

```bash
event=s1-cpp-first
stage=.runtime/s1-events/$event
python -m referee.s1_event plan --event "$event" --mode official \
  --roster "$COLLECTION/roster.json" --collection "$COLLECTION" \
  --calibration "$cal/audit/report.json" --calibration-runtime "$cal/ledger" \
  --environment-from "$HOSTED_PLAN" --entrants "$stage/entrants" --output "$stage/plan.json"
```

只有主理人已同意开赛，且这些作品允许公开时，才将 `plan.json` 与已核验的 `entrants/` 放入授权分支的 `events/<event>/`，触发 `official` 模式。素材、时间线原件和原始对话留在收卷目录。正式运行使用只读权限，编译和选手进程在锁定容器中执行。

## 恢复、汇总与重建

同一事件固定 Git 提交、事件 ID、分片总数和计划。跨运行恢复时 `resume` 填包含对应分片的真实 run ID。完全没启动过的分片可直接用 `only` 补跑。节点环境不一致、回执损坏或同局冲突会报错，保留原件后用冻结版本重跑受影响的分片。以下示例补跑第 2 片。

```bash
dispatch "{\"mode\":\"rehearsal\",\"event\":\"rehearsal-v1\",\"shards\":8,\"only\":[2],\"resume\":[$RUN_ID],\"storage\":\"log\"}"
```

若同一次 `study` 或 `rehearsal` 的对局分片全部成功，只有汇总失败，可在同一分支用 `report_run` 指定原运行。原运行须已结束。汇总使用原提交和原输入重建矩阵，读取原回执和回放。新运行只生成验证报告和 Actions 摘要。

```bash
dispatch "{\"mode\":\"rehearsal\",\"report_run\":$RUN_ID}"
# 研究对比的源 run 使用 mode=study
```

将各分片解压到 `$stage/incoming/<分片>/`，从云端回收该场实际绑定的计划。先比对各片计划，再导入、查看缺片并重建独立榜单。彩排省略最后两项校准参数。

```bash
for shard_dir in "$stage"/incoming/*; do
  cmp "$stage/plan.json" "$shard_dir/plan.json"
  python -m referee.s1_event import --plan "$stage/plan.json" --source "$shard_dir" --runtime "$stage/ledger"
done
python -m referee.s1_event validate --plan "$stage/plan.json" --runtime "$stage/ledger" --shards 8
python -m referee.s1_event publish --plan "$stage/plan.json" --runtime "$stage/ledger" \
  --output "$stage/site" --calibration "$cal/audit/report.json" --calibration-runtime "$cal/ledger"
```

打开 `site/<event>/index.html` 查看本场排名、互克矩阵和回放。逐对手与逐卡组统计在同目录的 `ranking.json`。正式结果为校准回执、选手对锚点、选手互打各计一次的联合 BT；页面另外列出锚点冻结定标分。重新发布可从同一计划及 ledger 重建。

## 将首期正式横评归档到 S1 社区榜

独立横评发布后，先核对名单、参赛包公开许可和正式报告，再决定是否启用这一届。社区池只接入一份已批准的正式归档。试战、彩排及只发布了独立榜的活动不会自动入池。按上节准备的目录操作，`OPENING_DAY` 填公开日期（UTC，`YYYY-MM-DD`）。

```bash
python -B -m referee.s1_opening pack --plan "$stage/plan.json" \
  --runtime "$stage/ledger" --entrants "$stage/entrants" \
  --calibration "$cal/audit/report.json" --calibration-runtime "$cal/ledger" \
  --date "$OPENING_DAY" --output "$stage/community"
```

打包器核验正式计划、冻结包、六锚点定标、完整回执和抽样回放。它从已审计的 9,000 局定标回执提取对手和赛果，连同计划、横评逐局回执及精选回放写入 `s1-opening-<SHA256>.zip`。保留原始定标报告与账本供复核。公开的 `opening/` 仅含索引和冻结参赛包，原始对话、计时素材、私有诊断留在收卷目录。

在已包含新版恢复脚本的干净发布分支上，本地检查所选归档。目标目录须为空缺，避免覆盖已有赛季记录。

```bash
test ! -e seasons/s1-preview/opening && cp -R "$stage/community/opening" seasons/s1-preview/
verify=$(mktemp -d)
python -B -m referee.s1_opening restore --runtime "$verify/ledger" --bundle "$stage"/community/s1-opening-*.zip
CR_BENCH_RUNTIME="$verify/ledger" python -B -m referee.records --site "$verify/site"
```

核对 `$verify/site/leaderboard.json` 的 S1 名次、BT 和区间与独立榜相同。9 人时应有 6,480 份横评回执，10 人时为 7,920 份，定标局另算。重复恢复相同归档不会增加局数，冲突或缺片须回查原件。

发布顺序如下。

1. 先确保默认分支已包含支持该文件名的 [历史恢复脚本](../../.github/scripts/restore-history.sh)。确认本届作品可公开后，将生成的 ZIP 按原名上传到已有的 `cr-benchmark-history-v1` Release。此时尚未入榜。
2. 只将 `seasons/s1-preview/opening/` 作为开榜数据合入默认分支。检查 Git 中的参赛包文件与本地一致。全量恢复只接受索引指定的归档，若文件缺失或校验失败，发布和排赛会中止。
3. 按原有发布流程重建结果页。后续资格赛、补赛和决赛分片从受信任的仓库提交读取选手包，校验作品摘要。无需为横评选手另开投稿 PR，也无需再跑社区的 600 局。
