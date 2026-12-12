# 游戏机制、公开观测与协议规范

本文档提供《皇室战争》在 CRForge `16.635.8` 中的客观机制、公开视野常见误区、查卡防爆规范、双赛道 SDK 摘要以及 `cr-benchmark.v1` 通信协议。全文保持策略中立，仅陈述平台事实与接口语义。

---

## 一、游戏机制、时间与场地口径

- **对局模式**：1v1 实时卡牌攻防，全部卡牌与防御塔统一 **16 级平等排位**。
- **时间与决策步长**：
  - `1 tick = 50 ms`（20 tick/s）；裁判每 **`5 tick`（`0.25 s`）** 同步向双席请求一次决策（等待 / 出牌 / 激活技能）。
  - 常规阶段 **180 s**（3,600 tick）结束时按皇冠数定胜负；平冠进入最长 **120 s**（2,400 tick）突然死亡（先再破一塔即胜）；仍平进入 **Tiebreaker**（双方全部存活塔匀速扣血，血量最低的塔先倒下判负）。单局硬上限 `12,000 tick`（600 s）。
  - 拆掉对方国王塔立即 3 冠获胜。
- **场地坐标系**：
  - 棋盘 **`18 列 × 32 行`**（整数格 `col ∈ [0, 17]`、`row ∈ [0, 31]`），每格 **`1000` 竞技场单位**（总宽 `18000`、总高 `32000`）。格子 `[col, row]` 中心位于 `(col * 1000 + 500, row * 1000 + 500)`。
  - 河道中线为 `y = 16000`；左右两座桥中心约在 `x = 3500` 与 `x = 14500`。
  - **席位朝向**：**0 席与 1 席的 `x`（列）方向完全相同，左右不翻转**；仅 `y`（行）方向相反——0 席在下方（底线 `y = 0`，向大 `y` 进攻），1 席在上方（底线 `y = 32000`，向小 `y` 进攻）。
  - **6 座防御塔固定坐标**：
    - 0 席：国王塔 `[9000, 3000]`、左公主塔 `[3500, 6500]`、右公主塔 `[14500, 6500]`
    - 1 席：国王塔 `[9000, 29000]`、左公主塔 `[3500, 25500]`、右公主塔 `[14500, 25500]`
- **圣水与手牌循环**：
  - **6 费开局，上限 10 费**（满 10 费时继续等待会停止增长造成溢出）。
  - 回费节奏：前 120 s 单倍（倍率 `1.0`，约 `2.8 s/费`）→ 120–240 s 双倍（`2.0`，约 `1.4 s/费`）→ 加时最后 60 s 三倍（`3.0`，约 `0.93 s/费`）。
  - 每副牌 8 张、平时 4 张在手；打出 1 张后排到牌库末尾并补进 `next_card`，再打出 4 张后转回。
- **卡牌类型与特殊机制**：
  - **兵种**：区分地面（须经桥或特殊位移过河）与飞行（可直接越河）；区分近战/远程、单体/溅射，以及目标过滤（仅地面、地面与空中、仅建筑）。
  - **建筑**：持续存在并随时间掉血，占一定棋盘格面积，可改变只打建筑单位的寻路。
  - **法术**：即时生效或沿弹道飞行，对皇家塔伤害通常按比例衰减。
  - **部署延迟**：多数单位落地后需经历准备倒计时才能行动（读 `deployment_runtime.remaining_native_ms`）。
  - **觉醒（Evolution）**：出牌循环充能，就绪后下次打出变为强化形态（`form_code == 1`）。
  - **英雄 / 冠军主动技能**：英雄形态（`form_code == 2`）或冠军单位在场且技能窗口开放时，可消耗圣水触发主动技能。
  - **塔兵**：S1 固定公主塔（`159000000`）；S2 开放 4 种塔兵，通过 `towers[].tower_troop_id` 公开可见。

---

## 二、公开观测语义与高频误区

双席在同一 tick 各自接收 CRForge `PUBLIC` 观测：己方可见全部手牌、下一张牌预览、精确圣水、技能与觉醒状态；**对手未亮出的底牌与精确圣水不可见**。开发中请特别注意以下 8 个与引擎实际实现相关的易错点：

1. **禁止把 `Entity.native_data_global_id` 当成 `card_id`**：
   - `native_data_global_id` 是引擎底层数据表行 ID，与手牌 `card_id` 不同，传给 `cr::cards::find()` 会查不到或错查。
   - 场上实体判飞行请用 `cr::cards::airborne(entity.name)`，查唯一主单位属性请用 `cr::cards::find_by_unit(entity.name)`（多卡共用的单位名如 `Skeleton` 及衍生召唤物可能返回 `nullptr`）。
2. **`tower.active` 表示“存活”，而非“国王塔已苏醒开火”**：
   - 当前引擎投影将存活塔的 `active` 均设为 `true`，**休眠中的国王塔同样返回 `active: true`**；塔被摧毁后变为 `active: false` 且 `hitpoints: 0`。判断国王塔是否已苏醒应结合国王塔是否掉血或己方/敌方公主塔是否已倒塌。
3. **出牌与技能存在入队延迟，必须看 `effective_elixir` 与 `pending_actions`**：
   - 动作在某 tick 提交后先入队，于 `expected_execution_tick` 落地执行，期间费用已被扣入 `reserved_elixir`。
   - 实际可用圣水须读 `action_mask.reasons.effective_elixir`（即 `max(0, elixir - reserved)`），不要只读 `elixir_exact`；检查 `pending_actions` 可避免在入队窗口重复发出冗余动作。
4. **不要把 `players[own].hand` 下标直接当作 `hand_slot`**：
   - `hand` 数组可能跳过空槽；出牌槽号 `0..3` 必须以 `placements[slot]`（C++）或 `action_mask.placement_masks[str(slot)]` / `metadata.hand_runtime_by_slot`（Python）为准，并核对 `hand_slots[slot] == true` 及对应落点位图。
5. **特殊卡字段语义（镜像 / 觉醒 / 技能 / 护盾 / 法术塔伤）**：
   - **镜像（`28000006`）**：`visible_card_id` 为镜像自身 ID，实际复刻牌与真实费用须读 `effective_card_id` 与 `effective_cost`（基础费 + 1，切勿读静态 `base_cost`）。敌方出镜像若所复刻的牌此前未亮出，事件类型为 `card_revealed` 且不含 `effective_card_id`。
   - **觉醒与英雄形态**：手牌 `form_code` 中 `0` 普通、`1` 觉醒、`2` 英雄；查该形态 16 级实战数值用 `cr::cards::find_stats(card_id, form_code)`；觉醒循环进度看 `evolution_runtime_states` 的 `cycle_required`、`cycle_remaining`、`ready`。
   - **主动技能**：仅当 `source_entity` 在 `action_mask.ability_sources` 中且 `ability_id` 与 `ability_runtime_states` 匹配时才合法；`charges == null` 表示无使用次数上限。
   - **血量、护盾与法术对塔伤害**：静态表 `ranked_hitpoints` 仅为主单位本体（不含护盾），场上当前护盾读 `entity.shield`；法术对皇家塔伤害看 `ranked_crown_damage`（勿用 `ranked_damage`）。
6. **隐身 / 潜地实体与 `entity_kind` 空值**：
   - 敌方带 `hidden` 或 `invisible` 状态的单位（如隐身中的皇家幽灵、开技能隐身的弓箭女皇、潜地移动的矿工/掘地钻机）会暂时从 `entities` 列表消失，但其出牌或技能事件已在 `events` 中记录。
   - `entities` 含四种 `entity_kind`：`character`、`building`、`area`（仅公开可见区域体）、`projectile`（投射物）。其中 `area` 与 `projectile` 的 `hitpoints` / `max_hitpoints` 恒为 `null`；仅 `projectile` 可能携带 `visible_aim`。
7. **增量事件与延后揭示位置（防重复计数）**：
   - 每步 `events` 仅含本窗口新增事件，`seq` 按席位从 `1` 连续递增。
   - 部分敌方动作会先收到 `position: null` 的 `action_executed`，位置公开后再收到携带相同 `data.native_event_id` 的 `action_position_revealed`；统计对手出牌循环或估算圣水时须按 `native_event_id` 去重。
8. **`time.remaining_ms` 表示当前阶段剩余时间**：
   - 常规阶段返回常规剩余毫秒，进入 `phase == "overtime"` 后切换为加时阶段剩余毫秒，而非整局固定总倒计时。

---

## 三、查卡牌数据规范（防爆上下文铁律）

> **严禁将任一赛季的 `cards_stats.json` 全文读入上下文**（两季合计约 365 KB），也不要整文件通读 54 KB 的 `workspace/cpp/cards.hpp` 常量表。

- **查看 C++ 结构体字段定义**：
  ```bash
  sed -n '/^struct Stats {/,/^};/p; /^struct Card {/,/^};/p' workspace/cpp/cards.hpp
  ```
- **C++ 代码内查表**：
  - 手牌查属性：`cr::cards::find(id)`、`cr::cards::find_stats(id, form_code)`（使用 `ranked_hitpoints`、`ranked_damage`、`ranked_crown_damage`）。
  - 场上实体查属性：`cr::cards::airborne(entity.name)`、`cr::cards::find_by_unit(entity.name)`。
- **人工概览查表**：S1 牌池与 16 级属性速查见 [seasons/s1-preview/CARDS.md](../../seasons/s1-preview/CARDS.md)；S2 选卡列表与规则见 [seasons/s2-deckbuild/README.md](../../seasons/s2-deckbuild/README.md)。
- **按需抽查单张卡的完整 JSON**（查 S2 时把 `s1-preview` 换为 `s2-deckbuild`，末尾换为目标基础 `card_id`）：
  ```bash
  python3 -c 'import json, sys; print(json.dumps(json.load(open(sys.argv[1]))["cards"][sys.argv[2]], indent=2))' seasons/s1-preview/cards_stats.json 26000000
  ```

---

## 四、双赛道 SDK 接口摘要

### 1. C++20 SDK（`workspace/cpp/cr_arena.hpp` · `cards.hpp` · `cr_main.cpp`）
- 入口文件固定为 `bot.cpp`，实现两个回调（由官方 `cr_main.cpp` 负责协议收发，**勿复制官方 SDK 文件进投稿包**）：
  - `void init(int seat)`：每局开局调用一次，重置全部跨帧状态。
  - `cr::Action decide(const cr::Observation& obs)`：每 5 tick 调用一次，返回 `cr::wait()`、`cr::play(slot, col, row)` 或 `cr::activate_ability(source_entity, ability_id)`。
- 常用辅助接口：
  - `obs.own_player()`：己方手牌、牌库、圣水、技能（`abilities`）、觉醒（`evolutions`）。
  - `obs.own_y(y)`：绝对纵坐标转为距己方底线的纵深（`0..32000`）；`obs.is_own_side(y)`：己方半场返回 `true`（河道中线 `y = 16000` 返回 `false`）；`obs.own_row(row)`：己方相对行号与 `cr::play` 绝对行号互转（列号 `col` 不变）。
  - `obs.is_legal_cell(slot, col, row)` / `obs.legal_cells(slot)`：查询合法出牌格。
- 输出与包含纪律：调试日志一律写 `std::cerr`，**严禁向 `std::cout` 输出任何内容**；`#include` 仅允许标准库、官方 SDK 与本投稿目录内相对路径头文件。

### 2. Python / ONNX SDK（`workspace/sdk/cr_benchmark/__init__.py`）
- 入口调用 `cr_benchmark.serve(decide, start=None)`。
- 在 `start(message)` 内加载 `.onnx` 并配置单线程 CPU 推理（`intra_op_num_threads = 1`、`inter_op_num_threads = 1`、`providers = ["CPUExecutionProvider"]`）。
- 辅助函数：`is_legal_cell(obs, slot, col, row)`、`legal_cells(obs, slot)`、`bitmap_cells(encoded)`、`events_since(obs, sequence=0)`、`wait()`、`play(slot, col, row)`、`activate_ability(source_entity, ability_id)`。
- 调试日志一律输出到 `sys.stderr`，禁止污染 `sys.stdout`。

---

## 五、进程通信协议（`cr-benchmark.v1`）

每席每场启动一个常驻子进程。裁判向 `stdin` 写入一行 UTF-8 JSON，BOT 向 `stdout` 回复一行 UTF-8 JSON 并立即 flush；超出单步时限时裁判按 `wait()` 推进并丢弃迟到回复。

### 1. 握手与结束
```jsonl
{"protocol":"cr-benchmark.v1","type":"start","seat":1}
{"protocol":"cr-benchmark.v1","type":"ready"}
```
进程在收到 EOF 或 `{"protocol":"cr-benchmark.v1","type":"end"}` 后正常退出。

### 2. 完整 `observe` 样例
以下消息取自 CRForge `16.635.8`（p03 对 p19，种子 `160635801`，席 1，tick 125）。线上运行时整条消息占一行，此处展开展示完整字段结构：

```json
{
  "protocol": "cr-benchmark.v1",
  "type": "observe",
  "observation": {
    "version": "observation.v1",
    "owner": 1,
    "tick": 125,
    "phase": "normal",
    "time": {"elapsed_ms": 6250, "remaining_ms": 173800, "elixir_multiplier": 1.0},
    "players": [
      {"owner": 0, "crowns": 0, "tower_ids": [0, 1, 2], "private_state_visible": false},
      {
        "owner": 1,
        "crowns": 0,
        "tower_ids": [3, 4, 5],
        "private_state_visible": true,
        "hand": [26000026, 28000011, 26000012, 27000003],
        "deck": [26000040, 28000004, 26000030, 27000003, 26000000, 26000026, 26000012, 28000011],
        "cycle": [26000040],
        "next_card": 26000040,
        "elixir_exact": 5.225,
        "metadata": {
          "hand_runtime_by_slot": {"0": {"hand_slot": 0, "visible_card_id": 26000026, "effective_cost": 3.0, "form_code": 0}, "1": {"hand_slot": 1, "visible_card_id": 28000011, "effective_cost": 2.0, "form_code": 0}, "2": {"hand_slot": 2, "visible_card_id": 26000012, "effective_cost": 3.0, "form_code": 0}, "3": {"hand_slot": 3, "visible_card_id": 27000003, "effective_cost": 5.0, "form_code": 0}},
          "hand_slot_by_card": {"26000026": 0, "28000011": 1, "26000012": 2, "27000003": 3}
        },
        "ability_runtime_states": [
          {"version": "ability-runtime-state.v1", "source_entity": 6, "ability_id": "Knight_hero_Ability", "elixir_cost": 2.0, "cooldown_ms": 0, "remaining_cooldown_ms": 0, "charges": 1, "available": true, "phase": "ready", "attributes": {"controller_slot": 1, "source_card_id": 26000000, "native_ability_global_id": 3550016416, "native_button_state_raw": 2}}
        ],
        "evolution_runtime_states": [
          {"version": "evolution-runtime-state.v1", "card_id": 28000004, "deck_slot": 1, "phase": "cycling", "base_form_id": null, "current_form_id": null, "next_form_id": null, "cycle_required": 2, "cycle_remaining": 2, "ready": false, "active": null, "deployments_in_cycle": 0},
          {"version": "evolution-runtime-state.v1", "card_id": 26000012, "deck_slot": 6, "phase": "cycling", "base_form_id": null, "current_form_id": null, "next_form_id": null, "cycle_required": 2, "cycle_remaining": 2, "ready": false, "active": null, "deployments_in_cycle": 0}
        ]
      }
    ],
    "towers": [
      {"entity_id": 0, "owner": 0, "name": "KingTower", "position": [9000, 3000], "hitpoints": 7728, "max_hitpoints": 7728, "native_data_global_id": 35000000, "active": true, "tower_kind": "king", "tower_troop_id": null},
      {"entity_id": 1, "owner": 0, "name": "PrincessTower", "position": [3500, 6500], "hitpoints": 4858, "max_hitpoints": 4858, "native_data_global_id": 35000001, "active": true, "tower_kind": "princess_left", "tower_troop_id": 159000000},
      {"entity_id": 2, "owner": 0, "name": "PrincessTower", "position": [14500, 6500], "hitpoints": 4858, "max_hitpoints": 4858, "native_data_global_id": 35000001, "active": true, "tower_kind": "princess_right", "tower_troop_id": 159000000},
      {"entity_id": 3, "owner": 1, "name": "KingTower", "position": [9000, 29000], "hitpoints": 7728, "max_hitpoints": 7728, "native_data_global_id": 35000000, "active": true, "tower_kind": "king", "tower_troop_id": null},
      {"entity_id": 4, "owner": 1, "name": "PrincessTower", "position": [3500, 25500], "hitpoints": 4858, "max_hitpoints": 4858, "native_data_global_id": 35000001, "active": true, "tower_kind": "princess_left", "tower_troop_id": 159000000},
      {"entity_id": 5, "owner": 1, "name": "PrincessTower", "position": [14500, 25500], "hitpoints": 4858, "max_hitpoints": 4858, "native_data_global_id": 35000001, "active": true, "tower_kind": "princess_right", "tower_troop_id": 159000000}
    ],
    "entities": [
      {"entity_id": 7, "owner": 0, "name": "HogRider", "position": [6499, 11500], "hitpoints": 2711, "max_hitpoints": 2711, "native_data_global_id": 34000021, "entity_kind": "character", "shield": 0, "deployment_runtime": {"version": "deployment-runtime.v1", "phase": "deploying", "remaining_native_ms": 750, "remaining_wall_ms": null, "observed_tick": 125, "complete": false}},
      {"entity_id": 6, "owner": 1, "name": "KnightHero", "position": [11500, 20499], "hitpoints": 2822, "max_hitpoints": 2822, "native_data_global_id": -437504191, "entity_kind": "character", "shield": 0, "deployment_runtime": {"version": "deployment-runtime.v1", "phase": "deploying", "remaining_native_ms": 750, "remaining_wall_ms": null, "observed_tick": 125, "complete": false}}
    ],
    "action_mask": {
      "hand_slots": [true, true, true, true],
      "ability_sources": [6],
      "placement_masks": {
        "0": {"visible_card_id": 26000026, "effective_cost": 3.0, "form_code": 0, "bitmap": "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAD4//f/////////////////4x+Pfzz+8R/+f/j/4f+HP/AD"},
        "1": {"visible_card_id": 28000011, "effective_cost": 2.0, "form_code": 0, "bitmap": "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAD8////////////////////////////////////////////"},
        "2": {"visible_card_id": 26000012, "effective_cost": 3.0, "form_code": 0, "bitmap": "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAD4//f/////////////////4x+Pfzz+8R/+f/j/4f+HP/AD"},
        "3": {"visible_card_id": 27000003, "effective_cost": 5.0, "form_code": 0, "footprint_width_tiles": 3, "footprint_height_tiles": 3, "model_subcell_offset": [0.0, 0.0], "bitmap": "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAMD/j/9//v/5/+f/H/ADwA8APwAAAAAAPvD5wAcAAAAA"}
      },
      "reasons": {"effective_elixir": 5.225, "reserved_elixir": 0.0}
    },
    "events": [
      {"tick": 121, "owner": 1, "card_id": 26000000, "position": [11500, 20499], "entity_id": null, "event_type": "action_executed", "data": {"kind": "play_card", "form_code": 2}, "seq": 1},
      {"tick": 125, "owner": 0, "card_id": 26000021, "position": [6499, 11500], "event_type": "action_executed", "data": {"kind": "play_card", "native_event_id": "crforge.enemy.0", "form_code": 0}, "seq": 2}
    ],
    "pending_actions": []
  }
}
```

### 3. 落点位图与动作格式
- **落点位图**：32 行 × 18 列 = 576 位（72 字节标准 Base64），行优先排列：`i = row * 18 + col` 对应第 `i // 8` 字节自最低有效位起的第 `i % 8` 位；位为 `1` 且 `hand_slots[slot] == true` 时可选。
- **回复封装**：`{"protocol":"cr-benchmark.v1","type":"action","action":<动作对象>}`

| 动作 | 动作对象 | 合法条件 |
| --- | --- | --- |
| 等待 | `{"kind":"wait"}` | 始终合法 |
| 出牌 | `{"kind":"play_card","hand_slot":0,"target_grid":[4,10]}` | `hand_slots[slot]` 为真且目标格 `[col, row]` 在位图中为 `1` |
| 技能 | `{"kind":"activate_ability","source_entity":6,"ability_id":"Knight_hero_Ability"}` | `source_entity` 在 `ability_sources` 中且 `ability_id` 与本席状态匹配 |

### 4. 裁判故障错误码

| 错误码 | 含义 |
| --- | --- |
| `compile_error` / `illegal_include` | C++ 编译失败，或包含白名单以外的头文件 |
| `compile_timeout` / `compile_out_of_memory` / `compile_output_limit` | C++ 编译超过 30 s 时限、512 MiB 内存或输出限额 |
| `invalid_json` / `invalid_handshake` / `invalid_message` | 回复 JSON 无法解析、启动握手失败或消息外层字段非法 |
| `invalid_action` / `illegal_action` | 动作结构非法，或未通过当步合法掩码校验 |
| `unsolicited_output` / `output_limit` / `stderr_limit` | 重复或抢先输出、单条 stdout 超 8 KiB、整局 stderr 超 64 KiB |
| `startup_timeout` | 启动握手超时（`code` 15 s / `model` 30 s） |
| `timeout_limit` | 单局累计 15 次单步超时（前 14 次各降级为 `wait()`） |
| `seat_time_limit` | 本席累计决策应答等待超出赛道整局预算（`code` 40 s / `model` 75 s） |
| `out_of_memory` / `process_exit` | 隔离进程内存超限或异常退出 |
