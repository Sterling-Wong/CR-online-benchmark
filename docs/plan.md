# 皇室战争线上 AI Benchmark 平台落地路径

本文档规划如何从 MoonlightCR 拆分出一个独立公开子项目，参考 `meow-ai-arena` 的选手包、社区投稿和线上排位做法，建设一个面向公众的皇室战争对弈 BOT 评测与排位平台。[参考仓库](https://github.com/chen-006/meow-ai-arena) · [训练赛选手包](https://github.com/chen-006/meow-ai-arena/blob/main/soccer-train/workspace/README.md) · [线上排位](https://arena.meowllm.top/rank/)

## 1. 目标与核心定位

- **统一考场**　首版主要考 BOT 的出牌、落点、时机和应对。游戏资源锁定为当前 CRForge `16.635.8`，本地开发、自测和线上评测全程使用同一个 CRForge 核。手写和网络 BOT 共用 CRForge 的 `PUBLIC`（`observation.v1`）公开席位观测。卡组范围由平台提供，暂用 Top 20，可在发布前调整。组牌系统安排到 S2。
- **不限做法**　手写规则、搜索算法、让大模型写代码、训练神经网络权重，都用同一套公开协议和推理预算参赛。开发方式作为作品标签，成绩由实际对局决定。
- **先轻后重**　首发用 **GitHub 仓库 + 公开 Pull Request + 单台隔离评测机 + 静态结果页**。先交付选手包、官方 BOT、投稿、执行和结果查询。正式对弈安排、评分细则与出分方式留待后续确定。

```mermaid
flowchart LR
    Dev["参赛者 / Coding Agent<br/>用选手包开发和自测"] --> Sub["公开 PR<br/>源码、权重与 meta.json"]
    Sub --> Check["可信脚本验包<br/>锁定提交版本"]
    Check --> Arena["CRForge 隔离评测<br/>协议体检 + 可配置试跑"]
    Arena --> Receipt["核验逐局回执<br/>记录出战版本与结果"]
    Receipt --> Pub["发布静态结果页<br/>提交状态和可公开的逐局结果"]
```

---

## 2. 拆仓边界

新子仓库围绕外部选手需要的裁判、协议、自测工具和对局结果组织。公开交付、内部科研和线上运行资产各有自己的入口。

| 分类 | 内容 | 处理方式 |
| --- | --- | --- |
| **裁判底座** | CRForge 核、Java 桥接补丁、构建入口、席位视图和动作契约 | 以当前 CRForge 核为唯一对弈后端。子项目的代码、运行依赖、构建、回归测试、CI 和部署包全部围绕 CRForge。锁定上游提交、补丁、Java 版本、`16.635.8` 游戏表摘要和运行镜像摘要。 [构建脚本](https://github.com/Sterling-Wong/MoonlightCR/blob/main/tool/build/crforge.py) · [席位视图](https://github.com/Sterling-Wong/MoonlightCR/blob/main/core/environment/views.py) · [部署说明](https://github.com/Sterling-Wong/MoonlightCR/blob/main/docs/deployment.md#crforge-对弈后端) |
| **对局与回执** | 场次输入、逐局回执校验和轨迹记录 | 复用场次参数、摘要校验和按场续跑，绑定出战 BOT 版本与实际使用的牌组。为后续赛程和计分留出入口，回放从轨迹导出公开字段。 [轨迹归档](https://github.com/Sterling-Wong/MoonlightCR/blob/main/core/trajectory/archive.py) |
| **公开子项目** | 规则、协议、选手包、三套手写 BOT、B128 网络 BOT 和本地体检 | 新用户按 README 取得同版本运行资产后，就能在干净机器上跑通示例。B128 随包提供公开权重、ONNX 产物、推理入口、冻结词表与运行所需的静态资源，并附版本和摘要。 |
| **主项目** | 内部 IL/PPO 流水线、其余历史权重、受控外部模型和本地 `runs/` | 留在 MoonlightCR，用于训练和研究。子项目按独立发布所需范围抽取依赖。 |
| **线上评测环境** | 锁定的运行资产、投稿状态、逐局回执和发布过程 | 用持久运行目录保存评测状态。投稿执行环境只取得当次运行需要的输入，静态结果页读取已核验的回执。 |

**发布前先做一轮干净环境验证。** 现有 CRForge 源码直接从 GitHub 拉取。选手包沿用这个入口，锁定当前提交，并在 README 写清 `16.635.8` 配套数据表的准备步骤和校验方式。按外部选手的路径验证一次拉取、构建、建表和对局。暂用 Top 20 逐套核对卡牌、塔兵、技能、觉醒和落点，覆盖情况作为调整卡组范围的依据。[CRForge 数据表说明](https://github.com/voonhous/crforge/blob/81c05ce30c02180c3a03234ce6f77a3ea40e15cd/docs/game-tables.md)

### 新子项目目录层级

参考 `meow-ai-arena` 的 `workspace/` 选手工作区与社区投稿隔离方式，把多游戏分集结构调整为“单游戏 + 多赛季”，并将可信裁判代码与外部投稿目录在顶层分开：

```text
CR-online-benchmark/                   # 独立公开评测项目
├── .github/
│   └── workflows/                     # PR 预检、GitHub 托管矩阵评测与 Pages 发布
├── engine/                            # CRForge 锁定版本、构建入口与公开视野桥接
│   └── patches/                       # Java 桥接补丁
├── referee/                           # 可信裁判：协议驱动、沙箱运行、回执校验与发布
├── seasons/                           # 按赛季管理的规则、卡组池与公开对照种子
│   ├── s1-preview/                    # S1 固定 24 套卡组
│   └── s2-deckbuild/                  # S2 自组牌与五套决斗配置
├── bots/                              # 官方 BOT（与社区投稿同协议、同目录规范）
│   ├── weak/                          # 弱档基线
│   ├── mid/                           # 中档基线
│   ├── strong/                        # 强档基线
│   └── moonlight_ppo_basic_128/                # 网络 · B128（公开权重、ONNX 产物与推理入口）
├── workspace/                         # 选手开发套件（规则、协议、本地对战与体检）
│   ├── sdk/                           # 首发 Python 协议 SDK
│   ├── cpp/                           # C++20 SDK、属性与手写模板
│   └── templates/onnx/                # ONNX 训练与提交模板
├── submissions/                       # 社区公开投稿区（外部 PR 唯一允许改动的目录）
│   ├── s1/、s2/                       # 每季独立的 <login>__<bot>/ 投稿包
│   └── _example/                      # 两季可运行示例
├── results/                           # 已核验的公开对局结果与版本记录
│   └── <season_id>/                   # 按赛季归档结果
├── site/                              # 静态结果页与（阶段 2）网页回放门户
├── docs/                              # 公开跟踪计划、指南、赛制与验收资料
│   ├── plan.md                        # 路线图
│   ├── guide/                         # 参赛、协议与 Agent 指南
│   ├── design/                        # S1–S5 赛制方案
│   └── develop/                       # 各阶段验收记录
├── tests/                             # CRForge 回归、协议契约、沙箱与 B128 双观测测试
└── .runtime/                          # 本地与评测机持久运行目录（不入 Git）
```

---

## 3. 分阶段落地路径

### 第一阶段（MVP）· 跑通“本地开发 → 公开投稿 → 对局结果”

**本阶段目标**　外部开发者或 Coding Agent 能按 README 跑通本地对战，改出自己的 BOT，公开提交源码和所用权重，并在网上查到该版本的提交状态和对局结果。先把本地首次上手控制在 30 分钟内，评测等待时间按试运行数据估算。

| 步骤 | 要做的事 | 为什么要这样做 | 产出物 |
| --- | --- | --- | --- |
| **1. 冻结公开底座** | 按第 2 节验证当前 CRForge 独立构建和资产准备。赛季配置先写入可替换的 Top 20 卡组范围，按配置执行体检和试跑。正式模式、卡等、塔兵、加时和决策间隔随对弈细则确认。 | 本地和线上用同一套 CRForge 资源核对结果。调整牌池和对局参数时能复用同一评测流程。 | 独立子仓库、`Dockerfile`、资产清单、可编辑卡组清单、CRForge 回归样例 |
| **2. 定死进程外协议** | 以 `PublicSeatView` 的 `PUBLIC`（`observation.v1`）为唯一事实来源，通过常驻子进程的 `stdin/stdout` 发送版本化的精简逐行 JSON。对外按字段白名单保留稳定 ID、两席坐标、未知值、公开牌序和动作窗口，内部审计与来源证据由裁判留存。合法落点用 Base64 位图，写清网格方向和位序，公开事件按序号增量发送。SDK 提供落点查询和事件读取。文档写清 `wait` / 出牌 / 技能和错误码，日志走 `stderr`。 | 两席共享同一视野口径。选手能直接读局面，也能在自己的推理入口内转换模型张量。 | `PROTOCOL.md`、协议驱动器、协议样例和首发语言 SDK |
| **3. 准备参赛套件与官方 BOT** | 首发统一采用 **Python 入口 + 固定 CPU 依赖（含 ONNX Runtime）**。`workspace/` 提供模板、体检和本地一键对战。开发弱、中、强三套独立的手写 BOT。B128 用公开权重导出 ONNX，锁定词表和配套静态资源，先完成 PyTorch 与 ONNX Runtime 的等价性预检。四套 BOT 均走同一公开协议。 | 选手能从手写与网络样例起步，也能用不同强度的官方 BOT 调试自己的策略。 | `RULES.md`、模板、`play.py`、`check.py`、三套手写源码、B128 发布包和等价性报告 |
| **4. 接通公开 PR 与版本记录** | 每份投稿放在 `submissions/<作者>__<BOT名>/`，公开源码、`meta.json` 和参赛使用的权重。元数据记录作品名、入口、开发方式、代码与权重来源及许可。校验路径、文件类型、体积和依赖。用 PR 身份、提交 commit 和内容哈希标识版本，检查结果展示排队、体检、评测、完成或失败。 | 同名 BOT 更新后仍能追溯出战版本，其他选手能按公开产物运行该版本。 | 投稿规范、可信预检脚本、状态回报和版本清单 |
| **5. 搭建隔离评测与故障记录** | 受信任分支提供裁判、预检和发布逻辑。投稿构建和每席 BOT 使用各自的临时隔离环境，与裁判、另一席及发布凭据隔离。约束网络、文件、进程、CPU、内存和输出。对启动、每步决策和整局分别设运行时限，区分 BOT 超限、非法输出和评测环境故障。 | 单个程序出错后仍能保留诊断并继续其他场次。正式判罚可以在细则确定后读取同一份故障记录。 | 沙箱运行器、故障分类与回执、隔离验收样例。[GitHub Actions 安全实践](https://docs.github.com/en/actions/reference/security/secure-use) |
| **6. 记逐局账、发布对局结果** | 每场绑定双方 BOT 版本、CRForge 版本、镜像、牌组、种子和场次 ID。保存尝试记录与最终回执，续跑只补待完成场次，每场只发布一份正式回执。生成 `matches.csv` 和最小静态结果页，计分与榜单发布口径待定。 | 评测机中断后能恢复。选手能核对自己的提交状态和对局结果，后续可以从逐局记录接上计分。 | 持久运行目录、逐局结果下载、静态结果页和补跑入口 |

#### 首发提供哪些 BOT

| BOT | 要开发和交付的内容 | 验收 |
| --- | --- | --- |
| **手写 · 弱** | 开发一套基础规则 BOT，提供可阅读、可修改的完整源码。 | 能在临时牌池上稳定完赛，作为最容易上手的对手和参赛样例。 |
| **手写 · 中** | 开发一套独立的中档规则 BOT，具体策略实现由开发时决定。 | 在同一组内部测试对局中验证与弱档的强度差异。 |
| **手写 · 强** | 开发一套独立的强档手写 BOT，可按效果选用更完整的规则、搜索或组合策略。 | 在相同的测试条件下验证与中档的强度差异，并检查推理耗时。 |
| **网络 · B128** | 发布现有 B128 权重、ONNX 产物、词表、卡牌与效果静态特征，以及公开观测到模型张量的映射说明。记录源权重、导出产物和静态资源的版本及摘要。 | 在干净环境按 README 取得子项目、公开发布包和指定的 CRForge 资产，用 ONNX Runtime CPU 通过精简 `PUBLIC` 协议完成一局。 |

**B128 ONNX 等价性预检**　把同一份 `PUBLIC` 观测转换成同一组张量，给 PyTorch CPU 和 ONNX Runtime CPU 输入相同的 LSTM 初态。按事先约定的误差范围核对动作类型、手牌选择和落点 logits，并确认合法掩码一致。再用一段固定的连续观测核对每步输出的 `h/c` 与解码结果，覆盖开局、实体变化和技能可用等局面。

**B128 双观测小测**　用同一份权重和同一推理后端，在 CRForge 上比较两条观测路径。

- **公开观测组**　B128 接收与手写 BOT 相同的精简 `PUBLIC` 消息，在自己的推理入口内转换成模型张量。这是首发接入方式。
- **Full Fair V3 对照组**　B128 走现有 `FULL_ENCODER`，按 `moonlightcr-full-fair-v3` 编码。这条路径用于内部强度对照。

两组各做两项测试。

| 测试 | 怎么测 | 记录什么 |
| --- | --- | --- |
| **同局面决策对照** | 用固定开局和动作序列重放少量 CRForge 对局。两条路径从开局读取各自的观测、更新模型状态，在同一席位、同一 tick 用同一解码设置和随机种子做决策。局面沿固定动作序列推进。 | 动作一致率、首次分歧局面，以及等待、出牌、落点或技能的差异。同步记录公开观测适配中缺失的字段。 |
| **对打同一批手写陪练** | 两条路径分别对战同一版本的弱、中、强手写陪练，复用同一批卡组配对、座位安排、种子和运行预算。 | 按陪练档位汇总完赛数、胜平负和决策耗时，核对 `PUBLIC` 接法的完赛稳定性和实战强度。 |

**正式对弈与评分待定。** 先用可配置试跑验证裁判、BOT 强度分档和评测链路。正式对手安排、卡组分配、换边规则、局数、种子、判罚、计分和出分方式，统一留到后续确认。

**阶段 1 验收标准**

- 外部人员在干净机器上按 README 拉取锁定版本的 CRForge 并准备数据表。用固定种子和动作序列对照本地与线上 CRForge 裁判，核对公开观测、动作回执和终局。
- 用同一批 `PUBLIC` 观测做精简协议往返校验，逐格核对合法落点，确认稳定 ID、未知值和事件揭示顺序一致。用实际对局记录每步消息大小和编解码耗时。
- B128 通过同张量的 PyTorch / ONNX Runtime 等价性预检。干净环境只凭 README 列出的公开材料完成整局，按清单核对 ONNX 产物对应的源权重与静态资源摘要，记录每步 CPU 推理耗时。
- 三套手写 BOT 的源码和 B128 权重与推理入口可公开取得。四套 BOT 均能用 `PUBLIC` 观测在配置的卡组范围内完成对局。内部试跑验证手写三档的强度梯度，并留存 B128 的同局面决策记录与分档陪练战绩。
- 手写 BOT 和带权重 BOT 各提交一个公开 PR。两者走同一协议、裁判与资源限制完成试跑，静态结果页能按提交版本查到状态和对局结果。
- 用死循环、超内存、非法输出的测试 BOT 验证故障记录。模拟裁判故障和评测中断，确认恢复后同一场次只发布一份正式回执。

---

### 阶段 2 前置收口（S1 初版对外补强）

在进入阶段 2 前，针对 `Sterling-Wong/CR-online-benchmark` 当前初版补齐外部选手与 Agent 上手的最后几处断点（`AGENT_PROMPT.md` 已在阶段 2 步骤 3 安排，此处不重复）：

1. **协议样例与卡牌速查表**：在 `PROTOCOL.md` 补齐含真实 `towers`、`entities`、`events` 字段的完整 `observe` 样例，补录 `seat_time_limit` 错误码；新增 S1 牌池的卡牌 ID 速查表（`card_id` 对应名称、费用、兵种/建筑/法术与技能/觉醒信息），避免选手猜测字段。
2. **对齐 `workspace/check.py` 校验口径**：增加 `submissions/<GitHub登录名>__<作品标识>` 路径与命名检查（支持 `--author`），并为 `--smoke` 增加 `--local` 选项，兼容无 Docker 的本地调试环境。
3. **修复 Fork PR 拉取并完成真实线上联调**：将 `.github/workflows/preview.yml` 拉取提交改为 `git fetch --no-tags origin "refs/pull/${PR_NUMBER}/head"` 再核对 `HEAD_SHA`；在 `README.md` 补充线上结果页链接；用外部账号提一次真实 Fork PR，验收自托管 runner 评测、GitHub Pages 发布与评测机防刷门禁（如按标签或审批触发）。

---

### 第二阶段（可视化、组牌与社区生态）· 让结果“看得见”、让大模型“好参赛”

**本阶段目标**　让观众点开页面就能看懂 BOT 的打法、卡组差异和关键对局，让 Coding Agent 能自己读懂规则、跑体检并产出可提交的作品。组牌系统在 S2 引入。

| 步骤 | 要做的事 | 为什么要这样做 | 产出物 |
| --- | --- | --- | --- |
| **1. 做零安装网页回放器** | 将逐局轨迹转成版本化的压缩回放，显示单位、塔血、出牌和技能的时间线。先做二维棋盘、暂停、倍速和拖拽。公开回放过滤选手私有状态和日志，带测试开局信息的回放按后续披露规则发布。 | 选手能定位关键决策，观众可以分享已公开的对局。用实测决定采样密度和压缩大小。 | `REPLAY_FORMAT.md`、导出器、独立 `viewer.html` |
| **2. 丰富静态结果门户** | 在首发结果页上增加 BOT 档案、版本历史、卡组与对手战绩、回放入口、开发方式筛选。评测诊断按投稿方和运营方的访问权限提供，榜单按确定后的出分方式接入。 | 更容易看出一版 BOT 强在哪些卡组、弱在哪些对手，以及一次更新实际改善了什么。 | BOT 详情、对阵矩阵与嵌入式回放 |
| **3. 编写 AI Agent 参赛提示词** | 把协议、规则、样例、本地命令和投稿格式整理成 `AGENT_PROMPT.md`。训练侧按需求补轻量 `reset/step`、批量自对弈和权重导出接口，同时核对训练环境与正式裁判的公开观测和终局。 | Coding Agent 可以自主完成自测，人类参赛者也能替换训练算法后沿同一套工具投稿。 | `AGENT_PROMPT.md`、可选训练 SDK、训练环境一致性检查 |
| **4. 在 S2 引入组牌系统** | 增加组牌入口、卡组合法性检查和卡组版本记录。将提交的卡组绑定到对局回执，具体可选卡范围与组牌规则在 S2 定稿。 | 首版先把操作和应对评测跑通，S2 再纳入卡组构建能力。 | 组牌入口、卡组校验、S2 规则与卡组记录 |
| **5. 补社区运营规则** | 增加来源声明、重复投稿限制、撤榜、复测与申诉记录。每次裁判修订明确影响范围，保留旧榜和待重评版本。 | 选手能查清版本被退回或成绩改变的原因。 | 投稿规则、撤榜与复测流程、赛季变更记录 |

**阶段 2 验收标准**

- 网页能按开发方式筛选和按版本查询。点击已公开的对局可以回放，并跳到关键出牌或技能节点。
- 用 `AGENT_PROMPT.md` 引导一个 Coding Agent 写出合法 BOT，并通过本地 `check.py` 产出合规目录。
- S2 可提交并校验自组卡组，逐局记录能定位双方实际使用的卡组版本。

---

### 阶段 2.5（双赛道升级）· 手写 C++ 赛道与模型赛道分离

在线上完成一轮真实 Fork PR 联调后，复用同一套 CRForge 引擎、`cr-benchmark.v1` 协议、隔离裁判和网页回放，将参赛作品拆为两条独立赛道，避免手写规则与深度强化学习模型混排：

| 项目 | 手写赛道（`code`） | 模型赛道（`model`） |
| --- | --- | --- |
| **语言与产物** | C++20（`-O2`），单文件 `bot.cpp` 或轻量源码，禁止带模型权重 | Python 3.12 + ONNX Runtime CPU（沿用现有方案），允许提交权重 |
| **官方封装** | 仿 `meow-ai-arena` 提供 `cr_arena.hpp`（内置 JSON 解析、强类型观测结构体、位图查询）、`cards.hpp`（卡牌常量表）、`cr_main.cpp` 与 `template.cpp`，选手只写 `init()` 和 `decide()` | 沿用现有 `cr_benchmark` SDK、`workspace/templates/onnx/` 与 `PublicEnv` 训练入口 |
| **构建与隔离** | 新增独立隔离编译容器（断网、只读、限时限内存），编译产物再交给无网只读容器运行；提供 `build.py` 统一本地与线上编译参数 | 沿用现有固定 Python + ONNX 镜像，不触发安装 |
| **预算与榜单** | 收紧包体积与单步时限（如单步 100~200 ms），单出算法榜 | 保持神经网络适配的体积与时限预算，单出模型榜（后续可扩 GPU） |
| **Agent 提示词** | 仿 `meow-ai-arena` 拆为 **Prompt B（从零写 C++ BOT 并迭代）+ Prompt A（体检与 PR 提交）** | 使用 **Prompt A（已有 ONNX 作品打包体检与提交）** |

**主要改动**

1. **C++ 封装与隔离编译**：在 `workspace/cpp/` 交付官方头文件、主循环、模板和 `build.py`；在镜像与 `referee/` 中增加隔离编译步骤，把编译失败和运行故障分开记录。
2. **双赛道校验与预算**：在 `meta.json` 增加 `track`（`code` / `model`），`check.py` 与 `referee/packages.py` 按赛道分别校验文件后缀、体积上限和运行预算。
3. **官方基线与分榜展示**：提供 C++ 样例/基线 BOT，静态结果页按赛道分 tab 展示，同时保留跨赛道对照对局的扩展位。
4. **升级 `AGENT_PROMPT.md`**：拆为“Prompt A（提交已有作品）”与“Prompt B（从零写 C++ BOT 后衔接 Prompt A 提交）”，明确禁止修改裁判或官方文件。

**阶段 2.5 验收标准**

- 一份 C++ 手写投稿和一份 ONNX 模型投稿均能在隔离环境完成编译/加载、对局和回执发布，各自进入对应赛道页面。
- 故意提交编译报错、编译超时和非法 `#include` 的 C++ 样本，隔离编译容器能准确拦截并记录故障，不影响宿主与后续任务。
- 用新版 `AGENT_PROMPT.md`（Prompt B + Prompt A）可引导 Coding Agent 写出合法 C++ BOT 并通过本地 `check.py`。

---

### 第三阶段（正式赛制、评分天梯与参赛者全流程闭环）· 全面对标 `meow-ai-arena`

**本阶段目标**　在阶段 2.5 已打通的双赛道隔离底座上，按已定稿的 [S1 固定卡组榜方案](design/s1-design-proposal.md) 与 [S2 决斗赛方案](design/s2-design-proposal.md)，一次性补齐对标 `meow-ai-arena` 的全部参赛者全流程能力：**上手自检 → 开发/并行训练 → 本地多局测强估分 → 规范 PR 提交流程 → 云端多并行 Job 自动评测与失败诊断 → 三榜（总榜 / S1 / S2）发布与复盘**。

> **范围说明**：本阶段完成全部官方锚点配置结构、赛程定标脚本、统一竞赛提示词与 `CONDITIONS.md` 模板；实际调用各家外部大模型生成首批高分官方 BOT 的工作安排在本阶段验收完成后独立执行。

#### 开发顺序与实施清单

| 顺序 | 模块 | 要做的事 | 产出物 |
| --- | --- | --- | --- |
| **3.1** | **S1 24 套正式卡池与静态属性表** | 按 [s1-design-proposal.md](design/s1-design-proposal.md) 将 S1 卡池更新为 **24 套无重复真卡组**（覆盖 106 张基础卡与 5 位冠军），跑通全套 CRForge 回归；从 CRForge `16.635.8` 数据表导出机器可读的卡牌静态属性（血量、伤害、攻速、移速、射程、对空/对建筑、溅射、法术半径、技能简述）；同步更新 `CARDS.md`、`workspace/cpp/cards.hpp` 并修正 `PROTOCOL.md` 中旧的“仅 Python 进程”表述。 | `seasons/s1-preview/decks.json`（24 套）、`cards_stats.json`、更新后的 `CARDS.md` / `cards.hpp` / `PROTOCOL.md` |
| **3.2** | **裁判规则升级与多局复用底座** | 改造 `referee/battle.py` 与 `referee/runner.py`：① C++ 投稿**整轮评测只编译 1 次、复用二进制**，消除逐局编译开销；② 超时判罚改为**单步超时降级 `wait()`、单局累计 15 次判 `timeout_limit` 负**，回执记录超时次数与耗时分位（P50 / P95 / Max）；③ 单局累计思考上限收紧为 `code` 30~45s、`model` 60~90s（单步硬上限保持 200ms / 2000ms）；④ 支持多 worker 并发调度与按 `match_id` 自动复用回执。 | 升级后的 `referee/battle.py`、`referee/runner.py`、`referee/evaluate.py` 及回归测试 |
| **3.3** | **S1 赛程、BT 评分与本地测强（`challenge.py`）** | ① 实现 `referee/schedule.py`：将 S1 24 套牌的 276 组非镜像配对拆为 **23 轮（每轮 12 组 24 局）+ 1 轮镜像（48 局）= 600 局**；PR 标准档通过 `hash(commit_sha + season_salt)` 确定性抽 4 轮非镜像 + 1 轮镜像（144 局），本地与线上种子段隔离。② 实现 `referee/rating.py`：固定守门员一维 BT 定段（PR）+ 全图联合 Bradley–Terry 拟合（正式榜，锁定 `weak = 0`、强 10 倍 = `+400`、95% Bootstrap 置信区间）+ 榜单变厚后的同段邻居自动挑选。③ 交付 `workspace/challenge.py`（支持 `--fast` / `--full` / `--local` / `--workers`），输出逐对手战绩、耗时分位、预估 BT 分与可贴 PR 的 `summary.md`；`check.py --smoke` 升级为 4 局对称体检并在失败时直接回显编译/运行报错。④ 预置 `anchors.json` 结构、锚点全循环定标脚本与 `CONDITIONS.md` 模板。 | `referee/schedule.py`、`referee/rating.py`、`workspace/challenge.py`、增强版 `workspace/check.py`、锚点定标脚本与 `CONDITIONS.md` 模板 |
| **3.4** | **S2 决斗赛全卡全塔楼与双规格底座** | 按 [s2-design-proposal.md](design/s2-design-proposal.md) 升级 `seasons/s2-deckbuild/rules.json` 与 `referee/deckbuild.py`：① 开放 CRForge `16.635.8` **全卡（全部常规可玩卡）、全塔楼（4 种塔兵）、全形态（全普通形态 + 真实 `-ev1`/`-hero`）** 并完成引擎批量回归核验；② 补齐真实排位觉醒/英雄/冠军槽位限制；③ 解析阵容时按基础卡牌 ID 升序规范化排序防刷起手；④ 同时支持 **5 套决斗阵容**（全能 40 卡 / 1 张本命招牌卡最多进 5 套其余不重复，塔兵可重复）与 **1 套单卡组绝活**（评测自动映射 5 席），兼容 `deck.json` / `decks.json`；⑤ 接入 S2 赛程生成器（1 轮 5 套错排换边 = 10 局/对手；PR 120 局 = 60 局 S1 24 流派 + 60 局 S2 6 守门员，初期不足由 S1 补齐；合并补跑 180 局 S2 社区决斗 = 共 300 局）。 | 升级后的 `seasons/s2-deckbuild/rules.json`、`referee/deckbuild.py`、S2 赛程与全卡全塔楼回归测试 |
| **3.5** | **社区投稿规范、双阶段并行 CI 与诊断回显** | ① 升级 `referee/packages.py`：`meta.json` 新增 `written_by / model / tool / description / based_on`（兼容历史回执），允许附带 `NOTES.md`（≤ 64 KiB），校验普通作者在 S2 单赛季每赛道限 1 作品（新版替旧版，开发者除外）。② 新增 `.github/PULL_REQUEST_TEMPLATE.md` 与 `submissions/_example/`（S1 C++、S1 ONNX、S2 5 套/单套三份示范）。③ 升级 `.github/workflows/preview.yml`：PR 审批后拆 2~4 并行 Job 跑标准档（S1 144 局 / S2 120 局），将成绩单与脱敏截断后的编译日志、故障 tick、stderr 尾部和耗时分位写入 `GITHUB_STEP_SUMMARY`。④ 新增 `.github/workflows/leaderboard.yml`（PR 合并进 `main` 触发 `plan → evaluate` 6 并行只读 Job 复用 PR 回执补跑剩余局数 → `archive` → `publish`）。⑤ 在 `.github/scripts/prepare-hosted.sh` 为 CRForge 构建产物接入 `actions/cache` 加速启动。 | 升级后的 `referee/packages.py`、PR 模板、示范投稿、`preview.yml`、`leaderboard.yml`、缓存优化的 `prepare-hosted.sh` |
| **3.6** | **三榜门户、`LEADERBOARD.md` 与回放增强** | ① 升级 `referee/portal.py`、`referee/records.py`、`site/template.html`、`site/portal.js`：上线 **三大榜单 Tab**——**总榜（`0.5 × S1 + 0.5 × S2`，默认排双修选手，可选含单科参照）** / **S1 固定卡组榜** / **S2 决斗榜**；主表展示名次、选手、作者、赛道、模型与工具、阵容标签（`[全能 40 卡]` / `[XX专精]` / `[单套绝活]`）、BT 实力值（95% CI）、胜率与日期；档案页展示 `NOTES.md`、S2 五套卡表与单套胜率、对 S1 24 流派胜率表及决斗系列赛战绩。② 每次发布同步自动生成仓库内可读的 `LEADERBOARD.md`。③ `site/viewer.html` 轻量补齐双方已暴露卡牌/卡组展示（不改回放格式）。 | 三榜静态门户、自动生成的 `LEADERBOARD.md`、增强版 `site/viewer.html` |
| **3.7** | **模型训练骨架、全套 Agent 提示词与上手自检** | ① 升级 `workspace/training.py`：`PublicEnv` 增加 `fast=True` 跳过每步 JSON 往返提速，新增基于标准库 `multiprocessing` 的轻量 `VectorPublicEnv`。② 新增 `workspace/templates/onnx/train_example.py` 最小可跑端到端训练→导出→校验示范（附 S2 多卡组按己方 `deck` 路由权重示例）。③ 升级 `AGENT_PROMPT.md`（同步最新规则、`challenge.py`、元数据字段，补齐 **「提示词 C：从零训练并提交 ONNX 模型」** 与后续多模型横评用的统一开赛提示词）。④ 新增 `workspace/doctor.py` 一键环境自检（检查 Python/JDK/g++/Docker/CRForge/镜像并输出修复命令），补充 `README_en.md` 与英文版 Agent 提示词。 | 升级后的 `workspace/training.py`、`train_example.py`、完整版 `AGENT_PROMPT.md`、`workspace/doctor.py`、`README_en.md` |

**阶段 3 验收标准**

- **本地全流程**：新环境运行 `workspace/doctor.py` 可准确诊断依赖；分别用 C++ 模板与 ONNX 训练示例跑通 `workspace/check.py --smoke`（4 局）与 `workspace/challenge.py`（含耗时分位、超时降级校验、预估 BT 分与 `summary.md`），超时注入测试验证单步超时降级 `wait()`、累计 15 次判负。
- **S1 & S2 规则完备**：S1 24 套卡组与 S2 全卡/全塔楼/全形态全部通过 CRForge 回归；S2 校验正确放行“全能 40 卡 / 1 张招牌卡专精 / 1 套绝活”并准确拦截超槽位、非招牌卡重复、普通作者超额作品。
- **线上双阶段闭环**：模拟 Fork PR 走通“预检 → `benchmark-approved` 并行跑 PR 标准档 + `GITHUB_STEP_SUMMARY` 成绩与诊断输出 → 合并进 `main` 自动复用 PR 回执并 6 并行 Job 补跑完整档 → 刷新三榜门户与 `LEADERBOARD.md`”。
- **Agent 与训练可用**：用新版 `AGENT_PROMPT.md`（提示词 A/B/C）验证 Coding Agent 可走通手写 C++ 与 ONNX 训练打包自测；`VectorPublicEnv` 与 `train_example.py` 可在干净环境跑通导出并通过 `check.py`。

---

### 阶段 3.5（发布前收口：缺陷修复、三档 BOT 升级、竞技场门户与目录整理）

**本阶段目标**　在阶段 3 跑通赛制与评测骨架之后、正式接入首批大模型横评与对外开放社区投稿之前，完成四项关键收口：**修复阶段 3 核验暴露的 bug 与线上隐患、把官方 `weak / mid / strong` 从“协议占位脚本”升级为真正懂皇室战争机制的三档标杆并完成锚点定标、参考 `meow-ai-arena` 重做美观且实用的纯静态竞技场门户与 2D 回放页、彻底整理根目录文档与历史残留文件**。

#### 开发顺序与实施清单

| 顺序 | 模块 | 要做的事 | 产出物 |
| --- | --- | --- | --- |
| **3.5.1** | **Bug、线上隐患与评测体验修复** | ① 修复 `workspace/challenge.py` 中 `summary.md` 表格分隔符多 1 列导致的 Markdown 渲染失效。② 补齐 `engine/export_cards.py` 与 `workspace/cpp/cards.hpp`：把 `cards_stats.json` 中的核心静态属性（血量、伤害、攻速、移速、射程、对空/对地/仅建筑、溅射、法术半径等）导出为 C++ `constexpr` 常量，供手写 BOT 与 Coding Agent 直接调用。③ 解决 `.github/workflows/results.yml` 在 `main` 开启分支保护时用 `GITHUB_TOKEN` 直接 `git push` 刷新 `LEADERBOARD.md` 被 403 拦截的隐患（改为受控 bypass 规则、专用 Token 或自动更新 PR，并同步补齐 `preview.yml` 的 CRForge 缓存）。④ 升级 `referee/competition.py` 的 `archive` 汇总：合并各分片的耗时分位（P50/P95/Max）与首条脱敏故障日志，并在 PR 上自动发表/更新一条汇总评论（战绩、BT 预估分、门户与回放链接、排错日志）。⑤ 将 `.github/workflows/finals.yml` 的决赛互克矩阵与精选回放同步发布至 Pages 子路径，并在真实 GitHub 仓库跑通一次外部 Fork PR 全流程验收。 | 修复后的 `challenge.py`、含全属性的 `cards.hpp`、稳健的 `results.yml` / `ranked.yml` / `finals.yml` 与真实线上 Fork PR 验收记录 |
| **3.5.2** | **强 / 中 / 弱三档官方 BOT 全面开发与锚点定标** | 基于补齐静态属性的 `cards.hpp`，采用 **“定死 `weak` → 全力打磨 `strong` → 做减法拆出 `mid`”** 的顺序系统重做三档 C++20 官方基线，并用数值梯度与外部参照严格标定：<br>① **`weak`（固定 0 分原点）**：保持精简可读、正常圣水节奏出牌且零故障完赛，不做空地克制/拉扯/记牌，避免弱到“挂机”导致高分对手全胜失真。<br>② **`mid`（目标 `+200 ~ +300`，对 `weak` 对称胜率 75%–90%）**：保留基础空地匹配、建筑中置拉扯、法术解人海与残血斩杀、基础攻防与双倍加速，不带跨帧记牌与流派特化。<br>③ **`strong`（最低 `+400`，调参目标 `+450 ~ +600+`，对 `mid` 胜率 75%–90%）**：吃透 `cards.hpp` 全属性与跨帧记牌/圣水差估算，实现分流派策略（推进沉底、速转抢节奏、建筑保核、飞桶/矿工变位）、黄金位拉扯换路、精确法术斩杀与英雄/觉醒技能配合。<br>④ **防左手打右手校验与全循环定标**：以 `PPO_BASIC_128`（及独立试水 BOT）作为外部标尺验证三档胜率严格单调递增，核查 24 套牌无大面积短板（相邻档位至少 20/24 套胜率 ≥ 50%），抽看 5~10 局回放消除低级失误；为 `seasons/s2-deckbuild/anchors.json` 配齐差异化 5 套官方决斗阵容，离线运行 `referee.anchors` 冻结 S1/S2 真实 BT 分与 95% CI。 | 全面升级的 `bots/weak`、`bots/mid`、`bots/strong`、S2 官方 5 套参考阵容、已定标冻结的 S1/S2 `anchors.json` |
| **3.5.3** | **参考 `meow-ai-arena` 的竞技场门户与 2D 回放页重做** | 保持 GitHub Pages 纯静态构建与零后端运维，全面升级 `site/` 的视觉设计与复盘体验：<br>① **竞技场门户（`site/template.html`、`site/portal.js`、独立 `site/portal.css`）**：参考 `arena.meowllm.top` 的清晰层次与竞技感，设计顶部赛季总览英雄区（核心指标、快速参赛/提交指引）、三榜（总榜 / S1 / S2）切换与 Top 3 领奖台卡片；在 `referee/portal.py` 中支持将官方锚点（`weak / mid / strong / PPO`）以醒目标尺行同榜展示；主表用徽章清晰区分赛道（`C++20` / `ONNX`）、模型/工具、S2 阵容标签（`[全能 40 卡]` / `[XX专精]` / `[单套绝活]`）并可视化 BT 95% 置信区间条；优化选手档案页（`NOTES.md` 安全渲染、S2 五套卡表与单套胜率条、对 S1 24 流派胜率矩阵、决斗系列赛记录）并挂入精选对局与 `finals` 决赛互克矩阵入口。<br>② **2D 竞技场回放页面（`site/viewer.html`）**：支持页面内嵌与独立全屏打开（兼容本地拖放 `.json.gz` 与 `?replay=...&tick=...` 精确定位分享）；升级画布渲染（皇室战争风格双色棋盘格、河道与双桥、4 种塔兵视觉区分、地面/空中单位层级与阴影、血条/护盾条、单位简称标注、出牌与法术范围动效）；侧边栏提供双方选手/模型标签、已暴露卡组进度、塔血与估算费用/圣水走势、关键事件（出牌/技能/破塔/加时）一键跳转及键盘快捷键（空格播停、方向键步进、倍速切换）。 | 全新设计的 `site/template.html`、`site/portal.css`、`site/portal.js`、升级版 `site/viewer.html` 与支持官方标尺行的 `referee/portal.py` |
| **3.5.4** | **仓库文件整理、按赛季投稿分目录与模块化 Agent 提示词** | 解决根目录 `.md` 堆积、残留文件以及“靠 `deck.json` 隐式猜赛季导致多赛季无法独立演化”的问题，建立面向 S1–S5 的长期清晰结构：<br>① **按赛季划分投稿目录（方案 1）**：将投稿路径升级为 `submissions/<season>/<GitHub登录名>__<作品标识>/`（当前开放 `submissions/s1/` 与 `submissions/s2/`，未来无痛扩展 `s3/`–`s5/`）。改造 `referee/packages.py`、`referee/competition.py`、`referee/portal.py`、`workspace/check.py` 与 `workspace/challenge.py`：由赛季子目录显式确定赛季（不再靠有无 `deck.json`/`decks.json` 隐式推断），总榜按同作者同作品名（`<login>__<bot>` + 同赛道）自动关联跨季成绩，同时向后兼容历史回执与归档记录；同步更新 `submissions/_example/`。<br>② **升级 `AGENT_PROMPT.md` 为统一路由 + 模块化结构**：保留小白只需复制一句话的总入口，由 Agent 开场自动确认“起点（纯新人从零 / 已有成品 / 已有站内作品跨季拓展）× 目标赛季（单季 / 多季 / 全部已开放赛季）”，再按需组合模块 A（打包体检提 PR）/ B（手写 C++）/ C（训练 ONNX）/ D（旧作品跨季迁移升级）与各赛季增量卡（S1 / S2，预留 S3–S5）。<br>③ **精简根目录与文档分区**：根目录仅保留最核心的 3 个对外入口——`README.md`、`LEADERBOARD.md`、`AGENT_PROMPT.md`。将公开参考文档统一迁入 `docs/guide/`（`RULES.md`、`PROTOCOL.md`、`REPLAY_FORMAT.md`、`COMMUNITY.md`、`CONDITIONS.md`、`README_en.md`、`AGENT_PROMPT_en.md`）；将 S1–S5 赛制提案归入 `docs/design/`；计划与验收保留在 `docs/plan.md` 与 `docs/develop/`。<br>④ **清理残留与同步引用**：删除 WSL 残留的 `AGENTS.md:Zone.Identifier` 与阶段 1 过期模板 `workspace/templates/rule/`；确认 `AGENTS.md` 与 `docs/` 的 Git 跟踪策略；同步更新 `README.md`、`tests/test_contestant_entry.py`、`tests/test_cpp_sdk.py` 及所有相对链接，确保零死链、全测试通过。 | `submissions/s1/` 与 `submissions/s2/` 分赛季投稿底座、模块化 `AGENT_PROMPT.md`、干净整洁的根目录、`docs/guide/` 与 `docs/design/` 文档体系及全量通过的测试套件 |

**阶段 3.5 验收标准**

S1 与 S2 的相邻档位按双方互换席位的得分率验收，平局计半分，75% 和 90% 两个端点均通过。S1 以弱档为 0 分，中档须在 +200 至 +300 之间，强档须达到 +400，即相对弱档的胜负赔率达到 10 倍。S2 先用新卡组验证模型出牌和技能，再快查两组相邻对阵，最后用同一批回执完成全循环冻结。

- **缺陷清零与线上真跑**：`workspace/challenge.py` 生成的 `summary.md` 在 GitHub Markdown 中正确渲染；`cards.hpp` 包含完整卡牌静态属性并通过 C++ SDK 编译测试；真实 GitHub 仓库完成 1 次外部 Fork PR 从预检 → 审批 4 分片 + PR 成绩评论 → 合并 6 分片补跑 → Pages 与 `LEADERBOARD.md` 自动刷新（在分支保护开启下无 403 失败）。
- **三档 BOT 梯度与定标完成**：新 `weak / mid / strong` 在 S1 24 套与 S2 5 套卡池上零故障、零超时完赛（单步 P95 < 15ms）；全循环定标呈清晰单调梯度（`weak = 0` < `mid` < `strong`，相邻档位 95% CI 不重叠且对 `PPO_BASIC_128` 外部参照胜率单调递增，至少 20/24 套牌无明显短板）；`seasons/s1-preview/anchors.json` 与 `seasons/s2-deckbuild/anchors.json` 均为已冻结实测数值，`challenge.py` 标准档全部局数均有效参与 BT 预估。
- **前端与回放可用好看**：在桌面与移动端浏览器打开静态结果页，三榜、官方标尺行、筛选器、选手档案、决赛矩阵与嵌入式/独立回放页均可流畅交互；`viewer.html` 可清晰辨认塔兵、空地单位、血量、已暴露卡牌与事件跳转。
- **多赛季隔离、目录整洁与提示词可用**：同一作品可分别在 `submissions/s1/<user>__<bot>/` 与 `submissions/s2/<user>__<bot>/` 独立演化并自动关联进总榜，历史归档回执正常兼容；新版模块化 `AGENT_PROMPT.md` 能正确分流“纯新人全赛季 / 单赛季 / 老作品跨季拓展”三类场景；根目录仅保留约定入口文件，无过期模板和系统残留文件，全仓库链接校验与全套单测通过。

---

### 第四阶段（官方大模型锚点、平台化扩展与远期赛季，按需启动）

在阶段 3.5 收口验收完成后，按需求分批推进：

| 方向 | 要做的事 | 说明与参考 |
| --- | --- | --- |
| **1. 首批官方高分锚点与“模型造 BOT”专项赛** | 使用阶段 3/3.5 准备好的统一提示词与 `docs/guide/CONDITIONS.md` 规范，调用多家主流大模型产出首批官方高分 C++ / 模型参照 BOT，离线全循环定标并冻结进 S1/S2 初始守门员池；同步发布专项赛横评结果。 | 需外部大模型算力与人工监督，独立于阶段 3.5 工程开发。[参考条件记录](https://github.com/chen-006/meow-ai-arena/blob/main/soccer-train/CONDITIONS.md) |
| **2. 远期新赛季玩法** | 陆续拓展 **S3 超级选卡榜**（赛前 36 卡轮流 BP）、**S4 20 胜挑战**（3 败出局压力认证与徽章）、**S5 双人联赛与战队赛**（CRL 战队接力 / 2v2 协同）。 | 规划草案见 [S3](design/s3-mega-draft.md) · [S4](design/s4-20win-challenge.md) · [S5](design/s5-team-league.md) |
| **3. Web 投稿、多机评测与进阶观赛** | 当 PR 队列或 GitHub Actions 吞吐遇到瓶颈时，引入 GitHub 登录、Web/API 投稿、多台自托管评测机、GPU 推理赛道与浏览器人机挑战。 | 沿用现有不可变版本与 `match_id` 回执去重底座，按实际投稿量触发。 |

---

## 4. 平台验证与规则定稿状态

1. **运行资产（阶段 1 已完成）**　已锁定 CRForge `16.635.8` 提交、补丁与数据表摘要，支持干净环境冷构建与隔离运行。
2. **卡组范围与 BOT 分档（阶段 3 定稿，阶段 3.5 深化定标）**　已完成 S1 24 套无重复卡池与 S2 全卡全塔楼全形态底座；三档手写 BOT 已基于 `cards.hpp` 的静态属性完成升级，S2 四个官方 BOT 各配置五套阵容。S1 与 S2 分别通过 3,600 局和 1,560 局全循环完成冻结。逐档 BT 分、95% 区间和原始回执的复核方法见[阶段 3.5 验收记录](develop/STAGE3_5.md)。
3. **资源规格与评测机（阶段 3 调优并行，阶段 3.5 线上实测）**　已完成双赛道隔离编译、跨分片 prebuild、2 并发 worker 与超时降级容错；阶段 3.5 修复分支保护刷新 `LEADERBOARD.md`、补齐 PR 成绩评论与真实 GitHub Fork PR 闭环验收。
4. **门户呈现、分赛季投稿与目录规范（阶段 3.5 全面升级）**　在三榜（总榜 / S1 / S2）基础上，对标 `meow-ai-arena` 重做静态竞技场门户与 2D 复盘回放页；切换为 `submissions/<season>/<login>__<bot>/` 分赛季投稿目录与模块化路由 `AGENT_PROMPT.md`，并将根目录冗杂文档整理归档至 `docs/`。
