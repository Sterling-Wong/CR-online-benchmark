# S2 · 自组决斗榜赛季规则

> **赛季定位**：开放全卡（123 张基础卡 / 186 种形态，含普通、觉醒、英雄与 8 位冠军）及全部 4 种塔兵，同时考察构筑理解与决斗实战；对局只换边、不换牌。

---

## 一、目录与阵容规格（二选一）

- **作品目录**：`submissions/s2/<GitHub登录名>__<作品标识>/`
- **单作者限额**：普通参赛者在 S2 每条赛道**最多同时保留 1 个在榜作品**；更新原投稿目录过审后自动替换旧版，旧版记录保留存档。
- **必须且只能二选一放入一份阵容文件**：
  1. **单套绝活（`deck.json`，`cr.deck.v1`）**：提交 1 套 8 卡 + 1 个塔兵，评测自动映射到全部 5 个阵容槽，榜单标记 `[单套绝活]`。范例见 [example-deck.json](example-deck.json)。
  2. **五套决斗（`decks.json`，`cr.lineup.v1`）**：`decks` 数组含 5 套 8 卡 + 5 个塔兵（塔兵可跨套重复）：
     - 40 张主卡基础 ID 跨套互不重复 → 榜单标记 `[全能 40 卡]`；
     - 通过 `signature_card` 指定唯一一张基础招牌卡键在 2–5 套中复用，其余配卡跨套互不重复 → 榜单标记 `[XX专精]`。范例见 [example-decks.json](example-decks.json)。

### 单套牌内部构筑规则
- **可选牌型**：从 [rules.json](rules.json) 的 `cards` 字典选取 8 张基础 ID 互不相同的牌型；觉醒与英雄形态分别带 `-ev1`、`-hero` 后缀，每张基础卡只能选一种形态。
- **特殊槽位上限**：每套最多 **2 张觉醒**、最多 **2 张英雄或冠军**、两类特殊牌合计最多 **3 张**。
- **4 种塔兵 ID**：`159000000`（公主塔）、`159000001`（炮手）、`159000002`（匕首公爵夫人）、`159000004`（皇家厨师）。
- **防刷起手与槽位顺序**：裁判自动将每套主卡按基础 ID 升序排列，JSON 书写顺序不影响牌组版本或洗牌；`decks.json` 的数组顺序对应 `0..4` 号阵容槽位。

---

## 二、赛程与对手构成

每组种子打两局，仅互换 A/B 席位、各自保持所选卡组不变：

| 阶段 | 局数 | 对手与赛程说明 |
| --- | ---: | --- |
| **本地四局体检**（`check.py --smoke`） | `4` | 己方 0 号与 4 号阵容槽对 `bots/mid`（使用 S1 预设牌）各换边 |
| **本地测强**（`challenge.py`） | `--fast`: `20`<br>标准档: `120`<br>`--full`: `300` | `--fast` 从标准档分层抽取 10 局 S1 流派 + 10 局 S2 决斗（覆盖全锚点与己方 5 槽，同目录跑标准档自动复用回执）；标准档 60 局打 S1 流派 + 60 局打 S2 决斗守门员；`--full` 补满 300 局 |
| **线上 PR 资格赛** | `120` | 60 局打 S1 24 套固定流派验证基本盘 + 60 局打 S2 阶梯决斗守门员 |
| **合并正式榜** | `300` | 自动复用 PR 的 120 份回执，补跑 180 局 S2 社区决斗（5 套阵容各打满 60 局，按天梯匹配至多 18 位社区对手：4 守门员 + 10 邻近 + 4 跨段抽样） |
| **月度循环决赛** | `660` | 每月冻结正式榜前 **12 强**，两两五套错排换边打 10 局，生成独立互克矩阵与精选回放 |

---

## 三、官方锚点定标分

两季共用 S1 的 `weak = 0.0` 作为零点（完整定标与跨季分见 [anchors.json](anchors.json)）：

| S2 决斗锚点 | 策略目录 | 阵容目录 | S2 BT 基准分 | 95% 校准区间 |
| --- | --- | --- | ---: | --- |
| `weak-duel` | `bots/weak` | `lineups/weak/decks.json` | `-93.2` | `[-180.7, +4.1]` |
| `mid-duel` | `bots/mid` | `lineups/mid/decks.json` | `+212.9` | `[+133.7, +315.6]` |
| `strong-duel` | `bots/strong` | `lineups/strong/decks.json` | `+490.9` | `[+408.8, +605.4]` |
| `ppo-duel` | `bots/moonlight_ppo_basic_128` | `lineups/ppo/decks.json` | `+497.7` | `[+421.8, +603.0]` |

---

## 四、本地快速试战与资产索引

用脚手架一键初始化合规 S2 作品包（自带 `example-deck.json`，策略稳定后再替换为自组 `deck.json` 或 `decks.json`）：

```bash
python workspace/scaffold.py s2 code alice__deckbot     # ONNX 赛道将 code 换为 model
python workspace/play.py --season s2 --bot-a submissions/s2/alice__deckbot --bot-b bots/mid --deck-a 0 --deck-b p02 --seed 1
python workspace/check.py submissions/s2/alice__deckbot --author alice --smoke
python workspace/challenge.py submissions/s2/alice__deckbot --fast --workers 2
```

- `play.py` 中自组阵容席位通过 `--deck-a` / `--deck-b` 传 `0..4` 选择阵容槽位（固定预设对手传 `p01`–`p24`）。
- 回执的 `spec.deck_ids`、`spec.decks`、`spec.deck_versions` 记录每局实际自组卡组、塔兵与版本摘要。
- **本季资产**：[rules.json](rules.json)（合法牌型与槽位配置） · [cards_stats.json](cards_stats.json)（**禁全文读入上下文**，按 [查卡规范](../../docs/reference/GAME_AND_PROTOCOL.md#三查卡牌数据规范防爆上下文铁律) 抽查） · [example-deck.json](example-deck.json) · [example-decks.json](example-decks.json) · [submissions/_example/s2/](../../submissions/_example/s2/)（Participant 开表后可只读查阅）
- **平台通用赛制、预算与评分规则**：[docs/reference/RULES.md](../../docs/reference/RULES.md)
