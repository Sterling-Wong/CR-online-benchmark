# 输入瘦身与模型友好度优化方案

> 目标：在不改变公平公开视野（`PUBLIC`）与核心竞技深度的前提下，削减开发侧冗余上下文、运行时重复字节和 SDK 解析摩擦，让 Coding Agent 与强化学习训练把预算花在战术策略本身。

## 实测基线

- **开发侧资料量**：核心文档 + SDK + 卡牌/牌池数据合计约 **500 KB**，其中两份 `cards_stats.json` 占 **365 KB**（近 13,000 行）。
- **运行侧报文量**：真实对局实测单步观测平均 **4.7 KB**（P95 **6.5 KB**，峰值 **11.7 KB**），常规 3 分钟单局累计 **6.8 MB**，加时打满超 **11 MB**。

---

## 优化清单（按优先级排列）

| 优先级 | 优化项 | 状态 | 当前痛点 | 具体做法 | 预期收益 | 协议兼容 |
| --- | --- | --- | --- | --- | --- | --- |
| **P0-1** | **Agent 上下文分层减负** | 已落地 | 模型容易整文件读取 365 KB 的 `cards_stats.json`，瞬间耗掉十几万 token | 在 `AGENT_PROMPT.md` 明确分级读法：禁止通读 `cards_stats.json` 全文；写 C++ 直接读 `cards.hpp` 结构体定义，人工/概览读 `CARDS.md`（12 KB），查单卡细节用脚本抽查 | 合入机制与命令速查后，中文四条启动路径合计各约 **12.5–14 KB**（按文件字节数） | 完全兼容 |
| **P0-2** | **简化文档链路** | 已落地 | Agent 需横跨 5 个目录读取 10+ 文件，且 `A/B` 重复要求读 `README / RULES / PROTOCOL` | 去重 `A/B/C/D` 重复指令，给出按路径固定 **4 个文件**的启动最小必读清单，区分启动必读与按需查阅 | 消除无效跳转与重复读盘，降低上下文噪音 | 完全兼容 |
| **P0-3** | **C++ SDK 字段补齐与相对视角辅助** | 已落地 | `cr_arena.hpp` 未解析觉醒、部署倒计时、投射物瞄准、待落地动作与技能冷却；绝对坐标易写反 | 已在 `cr_arena.hpp` / `cr_main.cpp` 补齐强类型成员，并增加 `own_y()` / `is_own_side()` / `own_row()` | 无需手拆 `obs.raw` JSON，减少坐标与技能 bug | 完全兼容 |
| **P0-4** | **导出 16 级实战血量与伤害** | 已落地 | `cards.hpp` 仅法术对塔斩杀为 16 级值，单位 HP/伤害为未缩放原始值 | 已在 `export_cards.py`、`cards_stats.json`、`CARDS.md` 与 `cards.hpp` 同步补齐 `ranked_hitpoints` / `ranked_damage` | 可直接精确计算斩杀线、解场刀数与换血收益 | 完全兼容 |
| **P0-5** | **皇室战争游戏常识与核心机制速查** | 已落地 | 未玩过或记错版本的模型对游戏基本概念、节奏和场地坐标靠猜（如河道/双桥位置、圣水倍率、突然死亡、空地与拉扯规则） | 在启动必读链或 `B.md`/`C.md` 附半页精简“皇室战争速查”：<br>① **核心概念与胜负流程**：双路（左/右）+ 中央河道与双桥（`x ≈ 3.5 / 14.5`，`y ≈ 16`）；双方各 2 座公主塔 + 1 座国王塔（受击或破公主塔后激活）；常规 3 分钟（180s）+ 加时 2 分钟突然死亡（先破一塔即胜），打满按血量最低塔判 Tiebreaker。<br>② **圣水与手牌循环**：上限 10 费，前 2 分钟单倍（约 2.8s/费）、最后 1 分钟双倍（1.4s/费）、加时最后 1 分钟三倍（0.93s/费）；8 张卡组中 4 张在手，打 1 张后牌序队尾循环，利用对手已亮出的牌估计循环与可能的手牌。<br>③ **基础机制**：每 5 tick（0.25s）决策一次，16 级平等排位；卡牌分兵种（近战/远程、地面/飞行、单体/溅射、仅打建筑）、建筑（可中置吸引只打建筑的核心）、法术（瞬发/弹道，对塔有减伤）；下牌有约 1s 部署延迟；觉醒需出牌循环充能，英雄/冠军在场上时可消耗圣水触发主动技能。 | 消除大模型对游戏基本盘的常识盲区与旧版本幻觉，不靠背百科也能合理设计战术 | 完全兼容 |
| **P0-6** | **接口防坑与实体查表辅助** | 已落地 | ① `Entity.native_data_global_id` 不是 `card_id`，大模型极易错误调用 `cr::cards::find(native_data_global_id)` 拿到 `nullptr`；<br>② 已有神器 `cr::cards::airborne(entity.name)` 未在提示词暴露；<br>③ ONNX 线启动 4 文件未提示查 `PROTOCOL.md` 的 `observe` 样例与 `workspace/training.py` | ① 在 `cards.hpp` 补 `find_by_unit(std::string_view unit)` 辅助函数，并在 `AGENT_PROMPT.md` 明确写死：手牌查 `find(card_id)` / `find_stats(card_id, form)`，场上 `Entity` 查 `airborne(entity.name)` 与 `find_by_unit(entity.name)`（禁止拿 `native_data_global_id` 查 `find()`）；<br>② 在 `C.md` 明确指明构造完整局面特征须查 `PROTOCOL.md` 的 `observe` 样例及 `workspace/training.py`（`PublicEnv`/`VectorPublicEnv`）；<br>③ 在 `S1.md` 补上 `seasons/s1-preview/decks.json` 路径。 | 堵死 90% 大模型初次写防守与特征提取时必踩的映射大坑 | 完全兼容 |
| **P0-7** | **官方工具脚手架、打包工具与命令速查** | 已落地 | ① `doctor.py` 藏在投稿阶段 `A.md`，开发初期易先撞环境坑；<br>② `play.py` 缺参数样例、官方陪练 `bots/{weak,mid,strong}` 路径“隐身”；<br>③ 缺乏一键初始化/打包脚手架与给 Agent 用的本地回放解析命令行工具（Agent 看不了浏览器 `viewer.html`）；<br>④ 预算（内存/进程/超时 15 次判负）未在开发卡完整前置 | ① 提供并暴露 **最小官方脚手架命令表**（含直接可复制的调用方式与常用参数）：<br>• 环境自检：`python workspace/doctor.py [--local] [--training]`（前置到 `B.md`/`C.md` 第 1 步）；<br>• 一键初始化/打包脚手架（新增如 `workspace/scaffold.py` 或扩展 `check.py`）：一条命令按 `season × track` 自动建好 `submissions/<season>/<login>__<bot>/`、复制对应模板、`meta.json` 和 S2 示例卡组并校验打包规范，避免手工漏字段或抄错 `s1/code/meta.json`；<br>• 快速编译与单局对战：`python workspace/cpp/build.py <dir> --output /tmp/bot`、`python workspace/play.py --bot-a <dir> --bot-b bots/mid --deck-a p01 --deck-b p02 --seed 1 [--local]`（注明 S2 传 `0..4` 槽位与 `bots/{weak,mid,strong}` 陪练路径）；<br>• 4 局体检与测强：`check.py <dir> --author <login> --smoke [--local]`、`challenge.py <dir> --fast --workers 2 [--local]`；<br>• **Agent 专用回放/回执速查脚手架**（新增如 `workspace/inspect_replay.py <replay.json.gz>`）：一行命令输出终局、双方已暴露卡组、关键破塔/技能/出牌时间线与失误点摘要，替代 Agent 自己手写 gzip 解析脚本；<br>② 在 `B.md`/`C.md` 完整写明单步/累计/启动时限、内存/进程上限与 **15 次超时降级容错规则**。 | 让 Agent 开局即有顺手工具箱，显著减少查 `--help`、手写脚本和环境排错的无效轮次 | 完全兼容 |
| **P1-8** | **本地测强失利诊断与回放开销优化** | 已落地 | `challenge.py` 已输出圣水溢出、技能闲置与最弱 3 套卡组负局回放；但当前默认对所有档位（含 `--full` 600 局）全量开 `replay_public=True`，会增加 600 份 gzip 录制与磁盘开销 | 快速档与标准档逐局录制；全量档从第 1 局起每 11 局录一局（S1 55/600、S2 28/300），全场次保留回执与诊断。B.md 用 scaffold 按赛季、赛道建包 | 兼顾诊断价值与本地 600 局跑测速度 | 完全兼容 |
| **P2-9** | **协议紧凑模式与 RL 数值特征通道** | 远期按需 | 单步 4.7 KB 中存在 `hand_runtime_by_slot` 与 `placement_masks` 字段重复、4 张 72B 位图每帧全量重发；RL 采样构造大 Python 字典开销高 | ① 未来 `v2` 或可选紧凑协议：去重手牌字段、仅在手牌或塔变化时重发位图、精简键名；<br>② `VectorPublicEnv` 提供轻量 NumPy 数值观察模式，跳过大字典拼装 | 单步报文可从 **4.7 KB 压至 ~1 KB**（省 ~70% I/O）；RL 采样吞吐提速 **3–5×** | 需可选开关或 `v2` 协议 |

---

## 配套：专项横评时间建议（供 `CONDITIONS.md` 参考）

由于规则复杂度与单局仿真耗时显著高于物理小游戏，建议按赛道分层设限：

| 场景 | 建议时长 / 口径 | 说明 |
| --- | --- | --- |
| **手写 C++ 限时横评** | **2–3 小时**（120–180 分钟） | 留足“读文档 → 搭原型 → 跑 `challenge.py` 抓短板 → 3–5 轮迭代”时间 |
| **ONNX 模型 · 社区打榜** | **不限离线训练时长** | 如实声明算力、步数与来源，严格卡死推理预算与 100 MiB 包上限 |
| **ONNX 模型 · 限时横评** | **4–8 小时**（固定多核 CPU + 单卡 GPU） | 若压缩到 2–3 小时，允许“启发式教师/对局采集 → 监督蒸馏 + 短周期 RL 微调” |
