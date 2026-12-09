# B · 开发 C++20 策略

把这段放在提示词 A 前面。沿用已选赛季和作品标识。

```text
请从零实现一个 C++20 手写 BOT，参加所选赛季的 code 赛道，完成验证后衔接模块 A。

1. 读 README.md、docs/guide/RULES.md、docs/guide/PROTOCOL.md 和 seasons/s1-preview/CARDS.md。再读 workspace/cpp/cr_arena.hpp、workspace/cpp/cards.hpp、workspace/cpp/template.cpp 和 bots/weak/bot.cpp。
2. 按提示词 A 创建唯一的投稿目录，从 workspace/cpp/template.cpp 复制出 bot.cpp，参考 submissions/_example/s1/code/meta.json 写元数据。仅在投稿目录内开发，源码来源写明使用了官方模板。
3. 实现 void init(int seat) 和 cr::Action decide(const cr::Observation& obs)。从 obs.own_player() 读取本席，使用 obs.legal_cells(slot) 或 obs.is_legal_cell(slot, col, row) 选合法落点。0 席朝大 y 进攻，1 席朝小 y 进攻。需要技能时核对公开动作窗口及相应实体。有合法目标时返回 cr::play(slot, col, row) 或 cr::activate_ability(entity_id, ability_id)，其余局面返回 cr::wait()。日志写 stderr，stdout 由 SDK 管理。
4. 先以能稳定完赛的简单策略起步。用 python workspace/cpp/build.py <投稿目录> --output <临时路径> 检查编译，再用 workspace/check.py --smoke 与官方 C++ 陪练对打。用 workspace/play.py 将双方席位互换，在相同卡组和种子下比较结果。单步预算为 200 ms。
5. 根据回执与可公开回放定位失误，按同一批卡组、种子和席位迭代。向我汇报策略、体检命令、胜负、皇冠、终局 tick 和场次 ID。随后按提示词 A 完成版本检查及投稿流程，已经明确的作品信息沿用当前选择。
```
