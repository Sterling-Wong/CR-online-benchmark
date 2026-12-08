# CR Online Benchmark 协议

## 连接和进程

每席每场启动一个常驻 Python 进程。裁判向进程的 stdin 写入一行 UTF-8 JSON，BOT 向 stdout 回复一行 UTF-8 JSON 并刷新缓冲区。调试日志写往 stderr。裁判收到完整回复后才发送下一条请求。

裁判发送 `start`，`seat` 是固定席位编号。BOT 先加载模型和重置本局状态，再回复 `ready`。裁判发出 `observe` 后，BOT 在同一决策窗口回复 `action`。进程在 EOF 或收到可选的 `end` 消息后结束。

```jsonl
{"protocol":"cr-benchmark.v1","type":"start","seat":0}
{"protocol":"cr-benchmark.v1","type":"ready"}
{"protocol":"cr-benchmark.v1","type":"observe","observation":{"version":"observation.v1","owner":0,"tick":0,"phase":"normal","time":{"elapsed_ms":0,"remaining_ms":180000,"elixir_multiplier":1},"players":[{"owner":0,"crowns":0,"hand":[26000000],"deck":[26000000],"cycle":[],"next_card":null,"elixir_exact":3.5,"metadata":{"hand_slot_by_card":{"26000000":0},"hand_runtime_by_slot":{"0":{"hand_slot":0,"visible_card_id":26000000}}},"ability_runtime_states":[],"evolution_runtime_states":[]},{"owner":1,"crowns":0}],"towers":[],"entities":[],"action_mask":{"hand_slots":[true,false,false,false],"ability_sources":[],"placement_masks":{"0":{"visible_card_id":26000000,"effective_cost":3,"bitmap":"AQAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"}},"reasons":{"effective_elixir":3.5,"reserved_elixir":0}},"pending_actions":[],"events":[]}}
{"protocol":"cr-benchmark.v1","type":"action","action":{"kind":"play_card","hand_slot":0,"target_grid":[0,0]}}
{"protocol":"cr-benchmark.v1","type":"end"}
```

示例中 `observe` 缩减了开局实体和卡牌数量，保留了可执行动作的消息结构。

## 席位观测

`observation` 取自当席 CRForge `PUBLIC`。观测包含 `version`、`owner`、`tick`、`phase`、`time`、`players`、`towers`、`entities`、`action_mask`、`events` 和 `pending_actions`。运行证据和来源跟踪由裁判持有。

- `owner` 的取值为 0 或 1。坐标使用同一竞技场坐标系。席 0 从小 y 向大 y 进攻，席 1 从大 y 向小 y 进攻。x 从小到大对应相同的列。实体和事件位置以竞技场单位表示，每格 1000 单位。动作以网格整数表示。
- 同一席内，同一对象的 `entity_id` 与可见事件中的实体引用对应。`native_data_global_id`、`card_id` 和 `tower_troop_id` 标识版本固定的游戏数据。`null` 代表显式未知或当前没有取值，已知的 0 值照常传输。条件字段随事实可见性出现，例如投射物的 `visible_aim`。
- `players` 中双方都可以看到 `owner`、`crowns`、`tower_ids` 和私有状态是否可见。参赛席收到自己的 `deck`、`hand`、`cycle`、`next_card`、`elixir_exact`、技能和觉醒状态。`hand` 保留公开牌序，可能跳过空槽。出牌槽号取 `metadata.hand_runtime_by_slot` 或 `metadata.hand_slot_by_card`。`cycle` 是当前已知的牌序前缀。
- `action_mask.reasons.effective_elixir` 是当前可用圣水，`reserved_elixir` 是已预留圣水。`hand_slots` 是长度为 4 的布尔数组。每个已知手牌槽的 `placement_masks` 记录 `visible_card_id`、已知的 `effective_card_id`、`form_code`、`effective_cost` 和 `bitmap`，建筑还有可选的占地和模型锚点字段。`ability_sources` 列出当前可激活的实体 ID。
- 当前观察只包含新增 `events`。`seq` 对每席从 1 开始连续递增。按 `seq` 消费事件可保留公开顺序，对于随后揭示位置的动作，先收到 `position:null`，再收到具有相同 `data.native_event_id` 的 `action_position_revealed`。事件 `tick` 是 PUBLIC 报告的时刻。
- `pending_actions` 列出本席尚待执行的命令和预期执行 tick。`status` 来自裁判的待执行状态。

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
| `invalid_json` | 回复无法解析成 JSON |
| `invalid_handshake` | 启动回复与 `ready` 契约不符 |
| `invalid_message` | 消息类型、版本或外层字段不符合协议 |
| `invalid_action` | 动作类型、字段或参数类型不符合协议 |
| `illegal_action` | 动作未通过当步合法性校验 |
| `unsolicited_output` | 同一请求收到多条输出或提前发出回复 |
| `output_limit` / `stderr_limit` | stdout 回复或 stderr 日志超限 |
| `startup_timeout` / `decision_timeout` | 初始化或单步决策超时 |
| `out_of_memory` / `process_exit` | 隔离进程内存超限或进程退出 |

选手入口可调用 `cr_benchmark.serve(decide, start=None)`。SDK 负责逐行读取、回复和刷缓冲区。每次调用 `decide(observation)` 返回 SDK 的 `wait()`、`play(...)` 或 `activate_ability(...)`。
