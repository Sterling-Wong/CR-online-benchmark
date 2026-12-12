# B · 开发 C++20 策略

> 适用场景：从零编写 `code`（手写 C++20）赛道 BOT。开发前请先读完入口的「皇室战争速查」与 `workspace/cpp/cr_arena.hpp`。

## 第 1 步：检查环境并一键建包

在仓库根目录执行（把 `alice__first` 换成实际 `<登录名>__<作品标识>`，参加 S2 把 `s1` 换成 `s2`）：

```bash
python workspace/doctor.py                  # 本机无 Docker 调试可加 --local
python workspace/scaffold.py s1 code alice__first
```

`scaffold.py` 会自动创建合规目录、生成初始 `bot.cpp` 与 `meta.json`（S2 同步附带示例阵容）并通过静态预检。之后只在这一份投稿目录内开发，并按实际情况更新 `meta.json` 的署名与来源。若采用标准限时评测，在环境自检通过后运行 `python workspace/timer.py start submissions/s1/alice__first`（可用 `--budget <分钟>` 覆盖默认 `180` 分钟）启动计时。

## 第 2 步：实现两个回调函数

在 `bot.cpp` 中实现：

- `void init(int seat)`：每局开局调用 1 次，在此重置本局跨帧状态（如记牌表、圣水估算、上一帧记录）。
- `cr::Action decide(const cr::Observation& obs)`：每 5 tick（0.25 秒）调用 1 次，返回一个动作：
  - **读己方与落点**：`obs.own_player()` 获取己方手牌/圣水/技能/觉醒；`obs.legal_cells(slot)` 或 `obs.is_legal_cell(slot, col, row)` 查询当前可出格。
  - **视角翻转**：用 `obs.own_y(y)` 判断距己方底线的纵深，用 `obs.is_own_side(y)` 判断是否在己方半场，用 `obs.own_row(row)` 在相对行与出牌绝对行之间互转。
  - **查卡牌与场上实体**：手牌用 `cr::cards::find(id)` / `find_stats(id, form)`；场上敌我单位用 `cr::cards::airborne(entity.name)` 判飞行、`find_by_unit(entity.name)` 查属性（**切勿把 `native_data_global_id` 传给 `find()`**）。
  - **3 种返回值**：`cr::play(slot, col, row)`、`cr::activate_ability(source_entity, ability_id)` 或 `cr::wait()`。
  - **日志规范**：调试日志一律写 `std::cerr`，严禁向 `std::cout` 输出任何内容（`stdout` 由官方 SDK 独占）。

## 第 3 步：牢记运行预算与超时容错

| 资源 / 时限 | C++20 赛道上限 | 说明 |
| --- | --- | --- |
| 容器配额 | `1 CPU` / `192 MiB 内存` / `16 进程或线程` | 断网、只读挂载，编译限时 30 秒 |
| 启动握手 | `15 秒` | `init()` 须轻量 |
| 单步决策 | `200 毫秒` | 建议把实际 P95 压在 `15 ms` 以内留足云端余量 |
| 整局累计思考 | `40 秒` | 超出即判 `seat_time_limit` 负 |
| 超时容错 | **前 14 次单步超时降级为 `wait()`** | 单局同一席累计**第 15 次**超时判 `timeout_limit` 负 |

## 第 4 步：编译、对战与复盘迭代

1. 按入口的 [本地命令速查](../../../AGENT_PROMPT.md#五本地命令速查) 执行 `build.py` 验证编译，并用 `play.py` 与官方陪练（`bots/weak`、`bots/mid`、`bots/strong`、`bots/moonlight_ppo_basic_128`）在相同卡组和种子下互换 A/B 席对战。
2. 用 `check.py --smoke` 跑 4 局对称体检，再跑 `challenge.py --fast` 看 `summary.md` 的满费溢出占比、闲置技能步数与最弱 3 套卡组。
3. 用 `python workspace/inspect_replay.py <负局回放路径>` 在终端查看败局时间线，持续定向迭代策略。若处于标准限时模式，建议每轮测强后用 `python workspace/timer.py check` 核对剩余时间（`check.py --smoke` 与 `challenge.py` 会自动记录成绩与代码快照）。
4. 策略稳定完赛后，衔接 [A · 打包、体检与投稿](A.md) 完成最终核验并提交 PR（限时评测记得执行 `python workspace/timer.py finish`）。
