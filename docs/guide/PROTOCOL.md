# CR Online Benchmark 协议

## 连接和进程

每席每场启动一个常驻 BOT 进程（C++ 可执行文件或 Python 入口）。裁判向进程的 stdin 写入一行 UTF-8 JSON，BOT 向 stdout 回复一行 UTF-8 JSON 并刷新缓冲区。调试日志写往 stderr。裁判整行读取回复并保持请求对应关系。决策超过单步时限时，裁判按 wait() 推进并丢弃迟到的回复。

裁判发送 `start`，`seat` 是固定席位编号。BOT 先加载模型和重置本局状态，再回复 `ready`。裁判发出 `observe` 后，BOT 在同一决策窗口回复 `action`。进程在 EOF 或收到可选的 `end` 消息后结束。

```jsonl
{"protocol":"cr-benchmark.v1","type":"start","seat":1}
{"protocol":"cr-benchmark.v1","type":"ready"}
```

### 完整 observe 样例

以下消息取自 CRForge 16.635.8 的一场固定牌池对局。牌组为 p03 对 p19，种子为 160635801，样例来自席 1 在 tick 125 的观测。双方出牌生效后，观测包含六座塔、场上的野猪骑士与英雄骑士，以及本席刚收到的两条出牌事件。为便于阅读，这里展开了 JSON。在线传输时整条消息占一行。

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

席 1 可以在这条观测之后激活实体 6 的技能。

```jsonl
{"protocol":"cr-benchmark.v1","type":"action","action":{"kind":"activate_ability","source_entity":6,"ability_id":"Knight_hero_Ability"}}
{"protocol":"cr-benchmark.v1","type":"end"}
```

## 席位观测

`observation` 取自当席 CRForge `PUBLIC`。观测包含 `version`、`owner`、`tick`、`phase`、`time`、`players`、`towers`、`entities`、`action_mask`、`events` 和 `pending_actions`。运行证据和来源跟踪由裁判持有。S1 的卡牌 ID、基础费用和可用形态见 [S1 卡牌速查](../../seasons/s1-preview/CARDS.md)。

- `owner` 的取值为 0 或 1。坐标使用同一竞技场坐标系。席 0 从小 y 向大 y 进攻，席 1 从大 y 向小 y 进攻。x 从小到大对应相同的列。实体和事件位置以竞技场单位表示，每格 1000 单位。动作以网格整数表示。
- 同一席内，同一对象的 `entity_id` 与可见事件中的实体引用对应。`native_data_global_id`、`card_id` 和 `tower_troop_id` 标识版本固定的游戏数据。`null` 代表显式未知或当前没有取值，已知的 0 值照常传输。条件字段随事实可见性出现，例如投射物的 `visible_aim`。
- `players` 中双方都可以看到 `owner`、`crowns`、`tower_ids` 和私有状态是否可见。参赛席收到自己的 `deck`、`hand`、`cycle`、`next_card`、`elixir_exact`、技能和觉醒状态。`hand` 保留公开牌序，可能跳过空槽。出牌槽号取 `metadata.hand_runtime_by_slot` 或 `metadata.hand_slot_by_card`。`cycle` 是当前已知的牌序前缀。
- `action_mask.reasons.effective_elixir` 是当前可用圣水，`reserved_elixir` 是已预留圣水。`hand_slots` 是长度为 4 的布尔数组。每个已知手牌槽的 `placement_masks` 记录 `visible_card_id`、已知的 `effective_card_id`、`form_code`、`effective_cost` 和 `bitmap`，建筑还有可选的占地和模型锚点字段。`ability_sources` 列出当前可激活的实体 ID。
- 当前观察只包含新增 `events`。`seq` 对每席从 1 开始连续递增。按 `seq` 消费事件可保留公开顺序，对于随后揭示位置的动作，先收到 `position:null`，再收到具有相同 `data.native_event_id` 的 `action_position_revealed`。事件 `tick` 是 PUBLIC 报告的时刻。
- `pending_actions` 列出本席尚待执行的命令和预期执行 tick。`status` 来自裁判的待执行状态。

C++ 策略可从 `obs.own_player().evolutions` 读取觉醒剩余轮转次数 `cycle_remaining`，从 `abilities` 读取 `remaining_cooldown_ms` 和 `charges`。场上实体的 `deployment_runtime` 提供部署倒计时，投射物的 `visible_aim` 是已公开的瞄准坐标。对 `std::optional` 检查是否有值即可区分未知和已知的零。`obs.pending_actions` 的每条记录同时提供动作参数、`requested_tick` 和 `expected_execution_tick`。

判断位置时可将绝对纵坐标传给 `obs.own_y(y)`，所得距离以己方底线为零、向对方递增，单位与输入相同（每格 1000）。`obs.is_own_side(y)` 在己方半场返回真，河道中线 y=16000 返回假。策略用相对行号规划落点时，将行号传给 `obs.own_row(row)` 即可得到 `cr::play` 所需的绝对行号，列号沿用原值。

### 落点位图

每张位图包含 32 行、18 列，共 576 位。先遍历第 0 行的 18 列，再处理第 1 行，直至第 31 行。`i = row * 18 + col`，对应第 `i // 8` 个字节中从最低有效位起的第 `i % 8` 位。位为 1 表示该格可选。整张位图是 72 字节，采用标准 Base64 编码。仅在对应 `hand_slots` 为真时可以出牌。SDK 提供 `is_legal_cell`、`legal_cells`、`bitmap_cells`、`events_since`。

### 动作

每个响应恰好包含一个动作对象。动作立即提交当前决策窗口。

| 动作 | 对象 | 条件 |
| --- | --- | --- |
| 等待 | `{"kind":"wait"}` | 始终可用 |
| 出牌 | `{"kind":"play_card","hand_slot":0,"target_grid":[4,10]}` | 槽号必须可用且目标格通过位图 |
| 技能 | `{"kind":"activate_ability","source_entity":31,"ability_id":"AbilityName"}` | 实体在 `ability_sources` 中，技能标识与本席公开技能状态匹配 |

### 诊断

裁判将错误码写入运行记录，可在本地体检或试跑结果查看。

| 错误码 | 含义 |
| --- | --- |
| `compile_error` / `illegal_include` | C++ 源码编译失败，或包含无法使用的头文件 |
| `compile_timeout` / `compile_out_of_memory` / `compile_output_limit` | C++ 编译超过时间、内存或输出限额 |
| `invalid_json` | 回复无法解析成 JSON |
| `invalid_handshake` | 启动回复与 `ready` 契约不符 |
| `invalid_message` | 消息类型、版本或外层字段不符合协议 |
| `invalid_action` | 动作类型、字段或参数类型不符合协议 |
| `illegal_action` | 动作未通过当步合法性校验 |
| `unsolicited_output` | 同一请求收到多条输出或提前发出回复 |
| `output_limit` / `stderr_limit` | stdout 回复或 stderr 日志超限 |
| `startup_timeout` | 启动握手超时 |
| `timeout_limit` | 单局累计 15 次决策超时，前 14 次各降级为 wait() |
| `seat_time_limit` | 本席累计决策应答等待超过赛道预算 |
| `out_of_memory` / `process_exit` | 隔离进程内存超限或进程退出 |

C++ 入口实现 `init(int seat)` 和 `decide(const cr::Observation&)`，由官方主循环负责协议收发。Python 入口可调用 `cr_benchmark.serve(decide, start=None)`。SDK 负责逐行读取、回复和刷缓冲区。每次调用 `decide(observation)` 返回 SDK 的 `wait()`、`play(...)` 或 `activate_ability(...)`。
