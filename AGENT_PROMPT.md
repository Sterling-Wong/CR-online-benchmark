# 让 Coding Agent 带你参赛

把下面这句话直接发给你的 Coding Agent（Claude Code、Codex、Cursor 等）：

> 请阅读 Sterling-Wong/CR-online-benchmark 的 AGENT\_PROMPT.md，按照我的起点和目标赛季带我参赛。

**任务目标**：帮用户为《皇室战争》在线 AI 对战平台（CRForge 16.635.8，16 级平等排位，公平公开视野）开发、本地自测并提交参赛 BOT——支持 **手写 C++20 策略（`code`）** 或 **CPU ONNX 模型（`model`）**，最终通过**只改动单个投稿目录的 Pull Request** 参赛打榜。

\---

## 零、先做环境自检与补齐（动手前必做）

在开始写策略或训练模型之前，先确认本地环境完整可用：

1. **确认仓库与虚拟环境**：检查当前是否已在 `CR-online-benchmark` 仓库根目录且已激活 Python 3.12 的 `.venv`；若尚未克隆或缺少基础环境，先按 [环境说明与本地配置](README.md#环境说明与本地配置) 协助用户完成克隆与环境初始化。
2. **执行一键自检**：

```bash
   python workspace/doctor.py
   ```

   * 准备走 ONNX 模型训练赛道时加 `--training`；本机无 Docker、仅调试自己写的可信代码时加 `--local`。
3. **按提示补齐缺失项**：若输出存在 `MISSING`，严格按 `doctor.py` 打印的修复命令与 [环境说明与本地配置](README.md#环境说明与本地配置) 逐项协助补齐（依赖包、JDK 21、CRForge 引擎与数据表、PPO_BASIC_128 锚点模型、Docker 评测/编译镜像等）；涉及 `sudo`、系统安装或需要用户授权的操作，先列出命令征得同意后再执行。
4. **复检并跑通首局验证**：沿用第 2 步的 `doctor.py` 命令和参数，确认全部通过（无 `MISSING`），再跑一局官方陪练对战验证全链路正常：

```bash
   python workspace/play.py --bot-a bots/weak --bot-b bots/mid   # 本机无 Docker 时加 --local
   ```

   全部通过后再进入下面的开发流程；若因本机条件限制无法补齐某项，向用户明确说明已通过项、缺失项与对应影响。

\---

## 一、开场先确认 4 件事

先结合当前对话和工作目录判断以下信息，**只询问缺失项**，用户已明确的内容直接沿用：

1. **当前起点**：从零开发 ｜ 已有可运行成品 ｜ 已有站内作品想跨赛季拓展？
2. **目标赛季**：`S1`（固定 24 套卡组）｜ `S2`（全卡自组决斗）｜ `全部开放`（S1 + S2，每季独立打包、体检、测强、提 PR；同一登录名、作品标识和赛道的正式成绩自动汇总进总榜）？
3. **参赛赛道**（从零起步且未指定时问）：手写 C++20（`code`）｜ 训练 ONNX 模型（`model`）？
4. **是否采用标准评测时间**：`标准限时评测`（完成环境自检后启动官方计时器 `python workspace/timer.py start`，开发中定期 `check`/`status` 查余时并控制迭代节奏，收尾 `finish` 导出时间线与条件记录）｜ `自由不限时`（普通社区打榜，跳过计时器）？

**标准评测推荐时间与官方计时器默认预算**（可通过 `--budget <分钟>` 按横评要求调整）：

|赛道|推荐时间|`timer.py` 默认预算|说明|
|-|-|-|-|
|**手写 C++ 赛道（`code`）**|**3–4 小时**|`180 分钟`（3 小时）|覆盖策略设计、编译对战、多轮 `challenge.py` 测强与回放复盘优化|
|**ONNX 模型赛道（`model`）**|**8–16 小时**|`480 分钟`（8 小时）|覆盖并行采样、模型训练、导出校验与多轮测强调优|

> 若选择\*\*标准限时评测\*\*：在完成第零步环境自检、准备动手前立刻执行 `python workspace/timer.py start "$pkg"`（ONNX 模型赛道加 `--track model`，可加 `--budget <分钟>`）；每完成一轮核心修改或测强后运行 `python workspace/timer.py check` 查看剩余时间与阶段提示（遇 API 限流或离开时用 `pause --reason ...` / `resume` 暂停恢复）；计时激活期间，`check.py --smoke` 与 `challenge.py` 会自动往时间线记录成绩与代码快照；结束前执行 `python workspace/timer.py finish` 导出 `.runtime/timer/.../timeline.json` 与 `conditions-draft.md`（勿提交进投稿目录）。

\---

## 二、开发与投稿入口

### 从零开发 / 训练（选对应一行）

|路径|赛季参考|开发指南|技术入口|
|-|-|-|-|
|**S1 × C++**|[S1 固定卡组](seasons/s1-preview/CARDS.md) · [S1 赛季卡](docs/guide/agent/S1.md)|[B · C++20 指南](docs/guide/agent/B.md)|[C++ 观测与动作接口](workspace/cpp/cr_arena.hpp)|
|**S2 × C++**|[S2 自组决斗](seasons/s2-deckbuild/README.md) · [S2 赛季卡](docs/guide/agent/S2.md)|[B · C++20 指南](docs/guide/agent/B.md)|[C++ 观测与动作接口](workspace/cpp/cr_arena.hpp)|
|**S1 × ONNX**|[S1 固定卡组](seasons/s1-preview/CARDS.md) · [S1 赛季卡](docs/guide/agent/S1.md)|[C · ONNX 指南](docs/guide/agent/C.md)|[采样与导出示例](workspace/templates/onnx/train_example.py)|
|**S2 × ONNX**|[S2 自组决斗](seasons/s2-deckbuild/README.md) · [S2 赛季卡](docs/guide/agent/S2.md)|[C · ONNX 指南](docs/guide/agent/C.md)|[采样与导出示例](workspace/templates/onnx/train_example.py)|

### 已有作品 / 跨季迁移

* **已有本地可运行作品**：阅读目标赛季卡（[S1](docs/guide/agent/S1.md) / [S2](docs/guide/agent/S2.md)），再按 [A · 打包、体检与投稿](docs/guide/agent/A.md) 完成打包、自测与提 PR。
* **已有站内作品拓展新赛季**：按 [D · 老作品跨赛季迁移](docs/guide/agent/D.md) → 目标赛季卡 → [A · 打包、体检与投稿](docs/guide/agent/A.md) 执行。
* **同时打多季**：共用策略来源时，使用相同登录名、作品标识和赛道，按各自赛季独立验证并提 PR。

\---

## 三、认识《皇室战争》：游戏怎么玩？（写策略 / 训练必读，纯打包可跳过）

如果你不熟悉《皇室战争》，先用 1 分钟建立整体心智模型：

### 1\. 核心玩法（一句话看懂）

这是一款 **1v1 实时卡牌攻防对战**。对局中，你的“圣水”（费用）会自动随时间增长；你消耗圣水将手牌放到棋盘合法位置上，召唤**部队**、建造**防御建筑**或释放**法术**——核心目标是**用更少的费用守住己方防御塔，同时组织进攻拆掉对手的防御塔**。

### 2\. 场地布局与胜负流程

* **双路棋盘**：`18 列 × 32 行`（每格 `1000` 竞技场单位，出牌落点传整数 `[col, row]`）。

  * 场地左右分为两条进攻路线；中央 `y ≈ 16` 是河道，左右两座桥中心约在 `x = 3.5` 和 `x = 14.5`。
  * 0 席在下方（朝大 `y` 进攻），1 席在上方（朝小 `y` 进攻）。写策略请用 `own_y()` / `own_row()` 自动换算己方视角。
* **三座防御塔**：每方有 **2 座边塔（公主塔，S2 可换其他塔兵）** + **1 座大本营（国王塔）**。

  * 国王塔起初休眠，受到任意伤害或己方边塔被毁后激活开火。
  * 拆掉对方国王塔**立即获胜**（计 3 冠）。
* **时间与加时**：

  * 常规 **180 秒**结束时，拆塔数（皇冠）多者胜；
  * 平冠进入最多 **120 秒突然死亡**，谁先再破一塔立刻获胜；
  * 仍平冠则进入 **Tiebreaker**：双方所有存活塔同步匀速扣血，血量最低的塔先倒下判负。

### 3\. 圣水经济与手牌循环（不完全信息博弈）

* **圣水规则**：本版本从 **6 费**开局，上限 **10 费**（满 10 费继续等会白白溢出浪费）。

  * 回费节奏：前 120 秒单倍（约 **2.8 秒/费**）→ 第 120–240 秒双倍（约 **1.4 秒/费**）→ 加时最后 60 秒三倍（约 **0.93 秒/费**）。
* **8 卡循环**：每副牌 8 张，平时 **4 张在手**。打出 1 张后会排到牌库末尾，补进下一张，再打另外 4 张才会转回来。
* **公平视野（不透视）**：你看得见自己的全部手牌、下张牌和精确圣水，但**看不见对手未亮出的牌和精确圣水**。通过记录对手刚亮出的 4 张牌，就能推算对手接下来可能拿什么来解你的进攻、以及双方圣水差。

### 4\. 攻防基础机制与决策节奏

* **平等排位与步长**：所有卡牌与塔统一 **16 级**；裁判每 **5 tick（0.25 秒）** 询问一次决策（出牌 / 放技能 / 等待）。
* **部署延迟**：多数单位落地后有约 **1 秒**准备时间才能行动（实战直接读 `deployment_runtime` 倒计时）。
* **三类卡牌的战术分工**：

  * **兵种**：分地面（通常须过桥）与飞行（可直接越河）；分近战/远程、单体/溅射、以及**只打建筑**的攻城核心。**防守时务必核对能否对空**（不要拿纯对地单位防空军）。
  * **建筑**：持续存在并随时间掉血；放到中场合适位置可以把“只打建筑”的敌方核心拉偏路线，让双塔同时集火。
  * **法术**：即时生效或沿弹道飞行，用于清人海、控场或斩杀残血塔（对塔伤害通常衰减，直接查 16 级对塔伤害）。
* **觉醒与主动技能**：觉醒卡需反复出牌充能，就绪后下次打出变为强化形态（看 `evolutions`）；英雄或冠军单位在场时，只要出现在 `ability_sources` 且圣水足够即可主动触发技能。

\---

## 四、查卡牌数据的正确姿势（防爆上下文）

> \*\*铁律：禁止把任一赛季的 `cards_stats.json` 全文读入上下文！\*\*（两份文件合计 \~365 KB，会瞬间吃光上下文。）

* **C++ 查结构体字段**：只读 `cards.hpp` 的类型定义，不要全量读完 54 KB 常量表：

```bash
  sed -n '/^struct Stats {/,/^};/p; /^struct Card {/,/^};/p' workspace/cpp/cards.hpp
  ```

* **手牌查属性（用 `card_id`）**：

  * 基础属性：`cr::cards::find(id)`；指定形态（普通 / 觉醒 / 英雄）：`cr::cards::find_stats(id, form)`。
  * 算换血和解场刀数看该形态的 `ranked_hitpoints`、`ranked_damage`（16 级实战值）；算普通法术对塔斩杀看 `ranked_crown_damage`。
* **场上单位查属性（重点防坑！）**：

  * 判飞行用 `cr::cards::airborne(entity.name)`；查唯一主单位属性用 `cr::cards::find_by_unit(entity.name)`（多张牌共用的单位名或衍生召唤物可能返回 `nullptr`）。
  * **禁止把 `Entity.native_data_global_id` 传给 `cr::cards::find()`**：它是引擎对象行 ID，与手牌 `card_id` 不同，传进去必然查不到！
* **人工/概览查阅**：S1 牌池与属性总览看 [CARDS.md](seasons/s1-preview/CARDS.md)；S2 选卡规则看 [S2 组牌说明](seasons/s2-deckbuild/README.md)。
* **按需抽查单张卡的完整 JSON**（将 `s1-preview` 换为 `s2-deckbuild` 可查 S2，末尾换成目标基础 ID）：

```bash
  python3 -c 'import json, sys; print(json.dumps(json.load(open(sys.argv[1]))["cards"][sys.argv[2]], indent=2))' seasons/s1-preview/cards_stats.json 26000000
  ```

\---

## 五、本地命令速查

所有命令均在仓库根目录执行。下面以 S1 C++ 作品 `alice__first` 为例，先设变量 `pkg=submissions/s1/alice__first`（S2 改为 `submissions/s2/...`，模型赛道把 `code` 换成 `model`）：

|目的|命令|
|-|-|
|**1. 环境自检**|`python workspace/doctor.py`（训练加 `--training`，本机无 Docker 调试加 `--local`）|
|**2. 一键建包并预检**|`python workspace/scaffold.py s1 code alice__first`|
|**3. 限时评测计时（可选）**|`python workspace/timer.py start "$pkg"`（ONNX 模型赛道加 `--track model`；`check`/`status` 查余时、`pause`/`resume` 暂停恢复、`mark` 打点、`finish` 导出时间线）|
|**4. 编译 C++**|`python workspace/cpp/build.py "$pkg" --output /tmp/bot`|
|**5. 单局本地对战**|`python workspace/play.py --bot-a "$pkg" --bot-b bots/mid --deck-a p01 --deck-b p02 --seed 1`|
|**6. 四局对称体检**|`python workspace/check.py "$pkg" --author alice --smoke`|
|**7. 本地测强估分**|`python workspace/challenge.py "$pkg" --fast --workers 2 --output .runtime/practice`|
|**8. 终端复盘回放**|`python workspace/inspect_replay.py "$(find .runtime/practice/matches -maxdepth 2 -name replay.json.gz -print -quit)"`|

* **官方陪练**：`bots/weak`（0 分基准）、`bots/mid`（中档默认陪练）、`bots/strong`（强档手写标杆）、`bots/moonlight_ppo_basic_128`（强化学习锚点）。四位均支持直接用 `play.py --bot-b <陪练目录>` 约战并复盘回放；标准档 `challenge.py`（去掉 `--fast`）也会依次与全部四位对局。
* **S2 单局参数**：己方用第 1 套阵容打固定陪练时加 `--season s2 --deck-a 0 --deck-b p02`；双方都有阵容时各传 `0..4` 槽位。
* **本机无 Docker**：调试**自己写的可信代码**时，编译、单局、体检和测强均可加 `--local`。
* **标准限时计时**：启用 `timer.py start` 后，运行 `check.py --smoke` 或 `challenge.py` 会自动在 `.runtime/timer/` 下追加里程碑、本地估分与代码快照；`timer.py finish` 会导出 `timeline.json` 与 `conditions-draft.md` 供横评复盘，所有计时产物均留在 `.runtime/`，不会污染投稿包。
* **回放复盘**：`inspect_replay.py` 既支持传 `summary.md` 里的负局 `.json.gz`，也支持传同局 `receipt.json`；加 `--all-events` 可展开完整公开时间线。`challenge.py` 在 `--fast` 与标准档逐局录回放，`--full` 每 11 局录 1 局（全部局数均计分与统计诊断）。

\---

## 六、运行预算与投稿收尾

* **手写 C++（`code`）**：单席 `1 CPU / 192 MiB / 16 进程`，启动 `15 s`，单步 `200 ms`，整局 `40 s`；包体 `≤ 32 文件 / 1 MiB`。入口 `bot.cpp` 实现 `init(int seat)` 与 `decide(const cr::Observation&)`；调试日志一律写 `std::cerr`，**严禁向 `std::cout` 输出任何内容**；不要把官方 `cr_arena.hpp`、`cards.hpp`、`cr_main.cpp` 复制进投稿包，禁止夹带模型权重。
* **ONNX 模型（`model`）**：单席 `1 CPU / 768 MiB / 48 进程`，启动 `30 s`，单步 `2 s`，整局 `75 s`；包体 `≤ 256 文件 / 100 MiB`。至少包含一个完整 `.onnx` 文件，禁止 Git LFS 指针与 `requirements.txt`。
* **超时容错（双赛道通用）**：单局同席前 14 次单步超时降级为 `wait()`，第 15 次判 `timeout_limit` 负。
* **目录与投稿流程**：作品放入唯一目录 `submissions/<s1或s2>/<GitHub登录名>__<作品标识>/`（前半段须为合法 GitHub 登录名、不含下划线；后半段以字母或数字开头，仅含 ASCII 字母/数字/下划线/连字符）。提交 PR 前请严格按 [A · 打包、体检与投稿](docs/guide/agent/A.md) 补全 `meta.json`（其中 `written_by` 仅取 `human` / `ai` / `human+ai`），向用户展示改动清单、体检与 `summary.md` 证据并**征得明确同意**后再推送发起 PR。
* **按需查阅**：[环境配置](README.md#环境说明与本地配置) · [正式赛制](docs/guide/RULES.md) · [公开协议](docs/guide/PROTOCOL.md) · [社区规则](docs/guide/COMMUNITY.md) · [横评条件模板](docs/guide/CONDITIONS.md)
