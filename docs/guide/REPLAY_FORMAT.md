# 公开对局回放 v1

结果页的回放入口打开 `viewer.html`。可拖动进度、用播放键暂停、调整倍速，或点时间线跳到一次公开出牌或技能激活。下载 `.json.gz` 后也能用浏览器直接打开 `site/viewer.html`，再拖放文件或用文件选择器加载回放。浏览器需支持 gzip 解压的 `DecompressionStream`，也可用系统解压工具展开为 `.json` 再打开。

链接形如 `viewer.html?replay=replays/<match_id>.json.gz&tick=400`，其中 `tick` 可省略。回放、回执和页面在同一赛季目录下，可用静态 HTTP 服务共同托管。例如运行 `python -m http.server 8000 --directory results/s1-preview`，然后从结果页打开回放。

在仓库根目录运行 `python workspace/inspect_replay.py 路径/replay.json.gz`，可在终端查看终局、双方已亮牌、破塔与关键出牌。加 `--all-events` 展开全部公开事件。同目录有 `receipt.json` 时还会显示已记录的超时与练习诊断；也可直接传回执路径。

## 归档

每个回放是一个 UTF-8 JSON 对象，使用无时间戳的 gzip 压缩。评测进程从 CRForge 的两席 `PUBLIC` 观测抽取观众视角，在终局后把文件写入当前尝试目录。裁判核对 gzip SHA-256、比赛 ID 和终局，再将文件与正式回执一起保存到 `matches/<match_id>/`。回执的 `replay` 对象记录 `schema` 和压缩文件的 `sha256`。

发布器从已核验的回执重新核对回放，并仅在回执的可信场次配置 `replay_public` 为 `true` 时复制到 `replays/<match_id>.json.gz`。公开预览场次默认授权发布。操作者可以在 `referee.evaluate.evaluate(..., replay_public=False)` 跳过该场回放录制。公开试跑的回执仍按赛季规则记录开局参数。历史回执和 BOT 故障场次可能只有结果链接。

## JSON 字段

| 字段 | 值 |
| --- | --- |
| `schema` | `cr-benchmark.replay.v1` |
| `match_id` | 同正式回执的 64 位十六进制 ID |
| `board` | `cols:18`、`rows:32`、`units_per_cell:1000` |
| `result` | `winner`（0 为 A、1 为 B、null 为平局）、`tick`、`crowns`、`finish` |
| `frames` | 从 tick 0 到终局按 tick 严格递增的棋盘帧 |
| `events` | 按 tick 排序的公开出牌揭示和已执行技能 |
| `card_names` | 时间线里出现过的卡牌 ID 到 CRForge 名称的映射 |

棋盘帧有 `tick`、`elapsed_ms`、按 A/B 顺序排列的 `crowns`、`towers`、`entities`。典型 5 tick 决策间隔下，每 250 ms 一个样本，并补采终局。使用其他决策间隔时，在间隔达到 5 tick 后的第一个决策边界采样，出牌事件仍在每个边界收集。播放到两个样本之间时使用最近的已到达帧。

单位和塔含 `owner`、`entity_id`、`name`、`position`、`hitpoints`、`max_hitpoints`。单位附 `entity_kind`，塔附 `tower_kind`、`active`。使用 `(owner, entity_id)` 在帧间关联单位。坐标共享 [协议坐标系](PROTOCOL.md)，每格 1000 单位。网页将 A 席置于下方，y 越大越靠上。公开投影移除已摧毁的塔时，已见塔保留在其原坐标并显示 0 血。未知血量保留 null。

事件使用 `kind`、`owner`、`tick`、`card_id`、`position`。出牌类事件的时刻、卡牌和落点取自对方收到的公开揭示。落点可能为 null，后续揭示的位置作为独立事件出现。技能记录裁判确认的执行时刻与 `ability_id`，落点为 null。

| `kind` | 含义 |
| --- | --- |
| `play` | 对手视角首次报告已执行的出牌 |
| `reveal` | 对手视角首次揭示卡牌身份 |
| `position_revealed` | 对手视角随后揭示落点 |
| `ability` | 裁判已确认的技能激活 |

观众只看到双方各自能从对手席观察到的塔与单位。压缩文件的字段白名单仅包含上表内容及其公开子字段。手牌、牌序、圣水、动作掩码、待执行动作、日志和诊断均保存在各自的运行或协议路径。

新版 v1 回放还可携带公开的选手名称、赛道和模型（`participants`），已见单位的飞行属性（`flying_names`），已见卡牌的静态费用与法术半径（`card_stats`），以及赛制的起始圣水和基础回满耗时。采样帧可提供公开比赛阶段、回费倍率、塔兵 ID 和可见护盾。页面用公开出牌及技能费用估算圣水，未知费用会让该席估值显示为未知。旧回放仍可加载。

时间线可从采样帧定位破塔、进入加时，也能跳到公开出牌与技能。空格键播停，左右方向键逐帧步进，方括号键切换倍速。通过 HTTP 打开的公开回放可复制带当前 tick 的链接，也可全屏播放。

本机实测使用 CRForge 16.635.8，strong 的 p03 对 mid 的 p19，种子 160635801。对局于 tick 6116 终止，共生成 1,225 帧和 169 条事件，其中 12 条技能。JSON 为 2,424,026 字节，gzip 为 79,256 字节。
