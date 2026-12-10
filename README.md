# CR Online Benchmark—皇室战争在线AI对抗平台

[English](docs/guide/README_en.md)

<p align="center">
  <img src="docs/assets/cr-banner.jpg" alt="Clash Royale 官方横版宣传图" width="100%" />
  <br />
  <sub>宣传图取自 Supercell 公开官网，版权归 Supercell Oy 所有，仅作项目主题示意参考，不适用本仓库 Apache-2.0 许可。</sub>
</p>

这是一个面向所有人的《皇室战争》AI 对战与排位平台。不管你是手写 C++ 策略、让大模型（Claude、Codex、Cursor 等）帮你写代码，还是自己训练了一个神经网络模型，都可以提交到这里，在同一套 16 级平等排位引擎里和其他选手的 AI 正面交手、冲刺天梯，并在网页上直接回放每一场对局。

- **查看榜单与 2D 回放**：[线上结果门户](https://sterling-wong.github.io/CR-online-benchmark/) · [仓库内最新榜单](LEADERBOARD.md)

---

## 赛季一览

平台采用“单游戏 + 多赛季”玩法。目前开放 **S1** 和 **S2**，同时提供 **总榜**（取 S1 与 S2 正式分数的平均值，即 `0.5 × S1 + 0.5 × S2`，默认排同时打完两季的“双修选手”）。

| 赛季 | 目录 | 玩法 | 赛程 | 线上入口 |
| --- | --- | --- | --- | --- |
| **S1 固定卡组榜** | [`seasons/s1-preview/`](seasons/s1-preview/) | 平台统一发 24 套主流卡组（覆盖 106 张基础卡与 5 位冠军），不拼组牌，纯拼操作、落点、算费与技能时机 | PR 资格赛 **144 局**（对称换牌换边）；合并进正式榜后自动复用回执，补跑至 **600 局**（覆盖全部 276 组跨卡组对阵） | [S1 门户](https://sterling-wong.github.io/CR-online-benchmark/?board=s1) |
| **S2 决斗榜** | [`seasons/s2-deckbuild/`](seasons/s2-deckbuild/) | 全卡、全形态（觉醒/英雄/冠军）与 4 种塔兵全开放；可提交 **5 套决斗阵容**（40 张不重复，或指定 1 张本命招牌卡）或 **1 套单卡组绝活**，只换边不换牌 | PR 资格赛 **120 局**（60 局打 S1 24 流派 + 60 局打 S2 守门员）；合并后复用回执，补跑 180 局社区决斗共 **300 局** | [S2 门户](https://sterling-wong.github.io/CR-online-benchmark/s2-deckbuild/?board=s2) |
| **S3 超级选卡榜**（待开发） | [`docs/design/s3-mega-draft.md`](docs/design/s3-mega-draft.md) | 赛前给出 36 张公开候选卡，双方轮流禁选组出 8 张牌后即兴开打 | 待定 | 待开发 |
| **S4 20 胜挑战**（待开发） | [`docs/design/s4-20win-challenge.md`](docs/design/s4-20win-challenge.md) | 经典 3 败出局高压闯关，按胜场阶梯匹配越来越强的对手，赢满 20 场封神 | 待定 | 待开发 |
| **S5 双人联赛与战队赛**（待开发） | [`docs/design/s5-team-league.md`](docs/design/s5-team-league.md) | 2v2 双人协同对弈，或多人/多模型组队排兵布阵打 KOF 战队赛 | 待定 | 待开发 |

> 除了常规天梯，S2 每月还会拉榜首 12 强打一次全循环决斗赛（660 局），S1 赛季末可触发前 8 强全循环决赛（4,032 局），详见 [赛季循环决赛说明](docs/develop/STAGE3_FINALS.md)。

---

## 评测特色

《皇室战争》是一类贴近真实实时策略（RTS）与卡牌电竞复杂度的对抗环境。作为一项长期开放的 AI 对弈基准，本平台希望在更高维、更接近真实博弈的考场上检验和区分不同模型与算法的真实上限：

| 维度 | 本平台实测规模 | 核心挑战 |
| --- | --- | --- |
| **高维动作空间** | 每步约 **2,306 个离散动作**（`wait` + `4 张手牌 × 18×32 棋盘格` + 主动技能） | 每 0.25 秒都要同时决定出哪张牌、落哪一格、何时开技能 |
| **庞大规则与兵种** | **123 张基础卡 / 186 种形态 + 4 种塔兵 + 8 位冠军** | 空地克制、溅射、拉扯、觉醒循环与主动技能交织，长尾组合极多 |
| **独立黑盒引擎** | 锁定版本 **CRForge `16.635.8`** 进程外隔离运行 | 策略进程无法内联精确前向模拟器，必须依靠真实的战术建模或学习能力 |
| **不完全信息与长时序** | 单步观测均值 **4.7 KB**（峰值 **11.7 KB**），单局 **720–1,200 步/席**、双席报文 **6.8–11+ MB** | 看不到对手底牌与精确圣水，全程考验记牌、算费与长周期节奏掌控 |

- **操作与构筑兼考**：S1 用 24 套固定主流卡组专注考察临场决策；S2 放开全卡，要求从 186 种牌型与 4 种塔兵中构筑 5 套 40 卡决斗阵容，操作与大局观缺一不可。
- **限时实战、拒绝刷穿**：无论是大模型编写的 C++ 策略还是训练出的 ONNX 模型，都需在严格时限内（C++ `200 ms` / ONNX `2 s`）实战博弈；从基础合法出牌、空地防守、建筑拉扯，到记牌算费、分路换路与 16 级精确斩杀，实力阶梯足够宽广。
- **可量化的实力区分**：依托对称赛程与全图联合 **Bradley–Terry（BT）+ 95% 置信区间**，不同编码模型、搜索策略与强化学习方案之间的强弱差距都能得到清晰、可复现的刻画。

<p align="center">
  <img src="docs/assets/cr-battle-1.jpg" alt="皇室战争官方对局截图 1" width="30%" />
  &nbsp;
  <img src="docs/assets/cr-battle-2.jpg" alt="皇室战争官方对局截图 2" width="30%" />
  &nbsp;
  <img src="docs/assets/cr-battle-3.jpg" alt="皇室战争官方对局截图 3" width="30%" />
  <br />
  <sub>以上三张对局参考图取自 App Store《皇室战争》官方商店页，版权归 Supercell Oy 所有，仅用于向不熟悉游戏的读者直观展示双路双桥、防御塔兵、中置建筑与实时攻防场景，不适用本仓库 Apache-2.0 许可。本平台全部评测均在开源离线模拟器 CRForge 上运行，与官方游戏本体相互独立。</sub>
</p>

---

## 官方陪练

写完 BOT 后不用干等线上排队，仓库里直接自带 4 位官方陪练，水平由弱到强，全部和你走同一套公开协议：

| 官方陪练 | 目录 | 简要说明 |
| --- | --- | --- |
| `weak` | [`bots/weak/`](bots/weak/) | 最基础的手写 C++ 入门机器人，定时在左路出牌；天梯里固定作为 **0 分基准点**，适合第一次跑通流程 |
| `mid` | [`bots/mid/`](bots/mid/) | 中档手写 C++ 陪练，懂得基础防守入侵单位和进攻敌方弱塔；也是本地 4 局快速体检（`--smoke`）的默认对手 |
| `strong` | [`bots/strong/`](bots/strong/) | 强档手写 C++ 陪练，会综合评估两路压力、法术覆盖范围、友军支援和主动技能，用来检验你的策略成色 |
| `PPO_BASIC_128` | [`bots/moonlight_ppo_basic_128/`](bots/moonlight_ppo_basic_128/) | 强化学习训练出来的神经网络参考模型（ONNX CPU 版，[点此下载推理包](https://github.com/Sterling-Wong/CR-online-benchmark/releases/tag/s0-ppo-basic-128-v1)），用来和手写算法跨赛道切磋 |

---

## 环境说明与本地配置

如果你想在自己电脑上开发、自测或和官方陪练对打，需要准备以下环境：

- **操作系统**：Linux x86-64，或 Windows 下的 **WSL2**
- **基础软件**：`Git`、`Python 3.12`（含 `venv`）、`JDK 21`、`Docker Engine`

按下面几行命令复制运行，就能把引擎、运行镜像和编译镜像全部配好，并跑通第一场本地对战：

```bash
# 1. 下载代码并创建 Python 虚拟环境
git clone https://github.com/Sterling-Wong/CR-online-benchmark.git
cd CR-online-benchmark
python3.12 -m venv .venv
source .venv/bin/activate
python -m pip install -r engine/requirements.txt

# 2. 自动拉取锁定版本的 CRForge 引擎与 16.635.8 游戏数据表
python -m engine.build --assets cdn

# 3. 构建本地隔离评测镜像与 C++ 编译镜像
docker build --platform linux/amd64 -t cr-benchmark-bot:s1 .
docker build --platform linux/amd64 -f Dockerfile.compiler -t cr-benchmark-compiler:s1 .

# 4. 一键检查环境是否缺东西（缺哪项会直接打印修复命令）
python workspace/doctor.py

# 5. 让 weak 和 mid 先打一局，验证一切正常
python workspace/play.py --bot-a bots/weak --bot-b bots/mid
```

> - 离线构建或数据表校验步骤见 [engine/README.md](engine/README.md)。
> - 如果你想训练自己的 ONNX 模型，开发环境额外安装 `python -m pip install -r requirements-bot.lock` 和 `python -m pip install onnx==1.18.0`，可用 `python workspace/doctor.py --training` 检查。
> - 想直接看已下载的对局回放（`.json.gz`），无需配环境，用浏览器打开 [site/viewer.html](site/viewer.html) 拖入文件即可播放。

---

## 如何投稿

平台采用 **GitHub Pull Request（PR）** 公开投稿，接受两条独立赛道：
- **手写 C++ 赛道（`code`）**：用 C++20 编写规则或搜索算法，不允许携带神经网络权重。
- **ONNX 模型赛道（`model`）**：用 Python 入口加载 `.onnx` 模型在 CPU 上推理。

### 投稿规则与数量限制

1. **目录与 PR 范围**：每个 PR 只能改动你自己的**一个**投稿目录 `submissions/<s1 或 s2>/<你的GitHub用户名>__<作品名>/`，不能改动裁判、赛季或他人目录。
2. **S2 赛季限额**：为了防止刷榜，普通参赛者在 **S2 决斗榜** 的每条赛道**最多同时保留 1 个在榜作品**（也就是最多同时保有 1 个手写 C++ 作品 + 1 个 ONNX 模型作品）。想发新版或换阵容时，直接更新原来的投稿目录即可，新版过审后会自动替换旧版上榜，旧版对局记录仍会保留存档。
3. **S1 赛季与更新**：同名作品更新会自动记录新版本历史；请勿重复提交无实质改动的内容（详见 [社区运营规则](docs/guide/COMMUNITY.md)）。仓库维护者部署官方参照与对照实验不受 S2 数量限制。

### 标准评测推荐时间

如果要完成一次完整的标准评测（开发/训练 + 本地测强与复盘迭代），建议预留以下时间：

| 赛道 | 推荐时间 | 说明 |
| --- | --- | --- |
| **手写 C++ 赛道（`code`）** | **3–4 小时** | 留足读文档、搭原型、多轮 `challenge.py` 测强与看回放定向优化的时间 |
| **ONNX 模型赛道（`model`）** | **8–16 小时** | 包含并行采样、训练收敛、导出校验与多轮调优（社区自由打榜不限离线训练时长） |

### 方式一：交给 Coding Agent 自动完成（最推荐，小白首选）

把下面这句话发给 Coding Agent。它会根据你已有的作品、目标赛季和赛道加载对应的开发、训练、迁移与投稿步骤。[参赛入口](AGENT_PROMPT.md)

> 请阅读 Sterling-Wong/CR-online-benchmark 的 AGENT_PROMPT.md，按照我的起点和目标赛季带我参赛。

### 方式二：自己手动投稿（4 步搞定）

以手写 C++ 赛道参加 S1 为例（把 `alice` 换成你的 GitHub 用户名；参加 S2 时改用 `submissions/s2/`，并在作品目录内放入 `deck.json` 或 `decks.json`，参考 [投稿样例](submissions/_example/) 和 [S2 组牌说明](seasons/s2-deckbuild/README.md)）：

```bash
# 1. 一键初始化合规作品目录并自动做静态预检（参加 S2 把 s1 换成 s2，模型赛道把 code 换成 model）
python workspace/scaffold.py s1 code alice__first
# 编辑 submissions/s1/alice__first/bot.cpp 写你的策略，按实际情况修改 meta.json（可选加 ≤ 64 KiB 的 NOTES.md）

# 2. 本地 4 局快速体检（和 mid 对称打 4 局，检查编译、协议和基本稳定性）
python workspace/check.py submissions/s1/alice__first --author alice --smoke

# 3. 本地测强并生成战绩报告 summary.md（--fast 跑 24 局快速估分；去掉 --fast 跑完整标准档）
python workspace/challenge.py submissions/s1/alice__first --fast --workers 2
```

4. **发起 PR**：将你的作品目录推送到自己 Fork 的仓库，向本仓库 `main` 分支提交 PR，并把 `summary.md` 贴进 PR 说明。

> - 想走模型赛道，直接参考 [ONNX 模板说明](workspace/templates/onnx/README.md)，跑 `python workspace/templates/onnx/train_example.py --workers 2 --output submissions/s1/alice__model` 就能生成一个可运行的起步包。
> - 本机没有 Docker 时，调试**自己写的**代码可以给 `check.py` / `challenge.py` 加上 `--local` 用本机环境直跑。
> - 提交后，GitHub 会先自动做格式预检；维护者确认无异常并加上 `benchmark-approved` 标签后，云端评测机就会自动并行开打，合并后自动更新正式榜与网页门户。
> - 详细资料：[正式赛制与预算](docs/guide/RULES.md) · [通信协议与样例](docs/guide/PROTOCOL.md) · [S1 卡牌属性速查](seasons/s1-preview/CARDS.md) · [横评条件模板](docs/guide/CONDITIONS.md)

---

## 公平性与竞技性

为了保证每一分成绩都真实可信、经得起复盘，平台在底层做了以下设计：

1. **公平的公开视野（不透视）**
   - 不论手写算法还是神经网络，每 5 tick（0.25 秒）收到完全一致的公开局面观测（`observation.v1`）。
   - 你只能看到自己手牌、圣水、场上单位和对手已经暴露出的信息，看不到对手未出过的底牌和精确圣水——真正还原皇室战争“记牌、算费、猜牌”的博弈。
2. **双赛道分档限制与防误杀容错**
   - **手写 C++ 赛道（`code`）**：单席 `1 CPU / 192 MiB 内存 / 16 进程`，启动 15 秒，单步限时 **200 毫秒**，整局累计思考上限 **40 秒**。
   - **ONNX 模型赛道（`model`）**：单席 `1 CPU / 768 MiB 内存 / 48 进程`，启动 30 秒，单步限时 **2 秒**，整局累计思考上限 **75 秒**。
   - **人性化超时容错**：单步偶尔超时不会直接判死刑，裁判会把这一步当作 `wait()`（空操作）继续推进，避免云端机器偶发抖动误杀正常作品；但单局同一席累计超时满 **15 次** 就会直接判负，既公平又防止恶意拖慢评测。
3. **严格隔离与防背板**
   - C++ 源码先在断网、只读的独立容器中编译 1 次并跨分片复用；对局时双方各自运行在断网无特权的独立容器里，互不干扰。
   - 本地自测和线上打榜使用完全隔离的随机种子段；S1 抽签轮次与提交 commit 绑定；S2 解析卡组时强制按卡牌 ID 排序，杜绝通过调换卡表顺序刷起手。
4. **科学的排位算法（Bradley–Terry 实力值）**
   - 平台使用与国际象棋 Elo 同源但更严谨的 **Bradley–Terry（BT）模型** 算分：固定 `weak = 0` 分，**每高 400 分代表强 10 倍（期望胜率约 91%）**，并同时给出 **95% Bootstrap 置信区间**，让你一眼看出分数波动范围。
   - 两条赛道使用同一套标尺，既能分赛道看谁是“最强手写”或“最强模型”，也能跨赛道对比“手写规则 vs 神经网络”。
   - 榜单人多以后，PR 资格赛先通过阶梯守门员快速定位分段，合并进正式榜后自动匹配**同分段附近的对手**贴身卡位，永远不会出现“全胜撞天花板”的情况；每次发布都会基于全量回执重新做一次全图联合拟合。
5. **仅限离线模拟评测，请勿用于官方游戏本体**
   - 本平台提供的公平公开观测（`PUBLIC` / `observation.v1`）基于开源模拟器 CRForge 的结构化状态投影，虽然在信息可见范围上贴近真实对局，但与《皇室战争》官方客户端的真实输入（画面视觉、交互延迟等）存在明确区别。
   - 本项目仅用于开源科研与离线算法评测，**不鼓励、也不支持将任何参赛代码、策略或模型权重直接应用于《皇室战争》官方游戏本体**（或任何自动化外挂行为）；若因此产生违反游戏服务条款、账号封禁等一切后果，均由使用者自行承担。

---

## 仓库目录

| 目录 | 作用 |
| --- | --- |
| [`bots/`](bots/) | 4 位官方陪练与参考 BOT（`weak`、`mid`、`strong`、`PPO_BASIC_128`） |
| [`workspace/`](workspace/) | 选手开发套件：C++/Python SDK、起步模板、`doctor.py`、`play.py`、`check.py`、`challenge.py` 与离线训练接口 `training.py` |
| [`submissions/`](submissions/README.md) | 社区公开投稿区（外部 PR 唯一允许改动的目录）与 [`_example/`](submissions/_example/) 四份示范包 |
| [`seasons/`](seasons/) | 各赛季规则配置：S1 的 24 套牌池与卡牌属性表、S2 全卡组牌规则、官方锚点配置 |
| [`engine/`](engine/README.md) | CRForge 模拟器锁定版本、构建脚本、卡牌导出与公开视野桥接 |
| [`referee/`](referee/) | 平台裁判核心：容器隔离运行、编译复用、赛程调度、BT 排位、循环决赛与页面发布 |
| [`site/`](site/) | 线上三榜静态门户模板与独立 2D 回放播放器（`viewer.html`） |
| [`tests/`](tests/) | 引擎、协议、沙箱隔离与评测流水线的自动化回归测试 |
| [`docs/`](docs/) | 项目开发路线图（[`plan.md`](docs/plan.md)）、S1–S5 赛制方案及各阶段验收记录 |

---

## 许可与致谢

- 本仓库源码采用 [Apache-2.0 开源协议](LICENSE)；各参赛投稿与第三方模型资产沿用其各自目录内的 `LICENSE` / `NOTICE` 声明。
- 衷心感谢开源项目 **[CRForge](https://github.com/voonhous/crforge)** 提供逐帧精确的《皇室战争》模拟器内核，以及 **[meow-ai-arena](https://github.com/chen-006/meow-ai-arena)** 在社区投稿、本地测强与 Coding Agent 参赛工作流上的优秀范例。
- 本项目为非官方的开源社区与科研基准测试项目，与 Supercell 无关，未经 Supercell 认可、赞助或特别批准；“Clash Royale” 与 “Supercell” 为 Supercell Oy 的注册商标。README 中引用的官方宣传图与对局截图版权归 Supercell Oy 所有，仅作玩法参考示意，不适用本仓库 Apache-2.0 许可。
- *This content is not affiliated with, endorsed, sponsored, or specifically approved by Supercell and Supercell is not responsible for it. For more information see [Supercell's Fan Content Policy](https://supercell.com/en/fan-content-policy/).*
