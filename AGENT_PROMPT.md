# 让 Coding Agent 带你参赛（社区开发与投稿指南）

把下面这句话直接发给你的 Coding Agent（Claude Code、Codex、Cursor、Antigravity 等），它会按你的起点、目标赛季与赛道一站式完成开发、本地验证与 PR 投稿：

> 请阅读 Sterling-Wong/CR-online-benchmark 的 AGENT_PROMPT.md，按照我的起点和目标赛季带我参赛。

**任务目标**：协助用户为《皇室战争》在线 AI 对战平台（CRForge `16.635.8`，16 级平等排位，公平公开视野）开发、训练、跨季迁移或打包参赛 BOT——支持 **手写 C++20（`code`）** 或 **CPU ONNX 模型（`model`）**，最终通过**只改动单个投稿目录的 Pull Request** 参赛并进入公开排名。

限时横评走 [参赛手册](AGENT_PROMPT_PARTICIPANT.md)。由主理人指定当期赛季和赛道，开表使用 `timer.py start --participant`。组织横评见 [主理人手册](docs/participant/S1_ORGANIZER.md)。

**平台定位与策略开发原则**：本平台是开放式 AI 策略竞技场。参赛作品不仅需要面对官方陪练，还可能在正式赛程与赛季决赛中与其他开发者及 AI 模型提交的未知策略直接对抗。官方陪练用于开发测试、策略诊断与实力定标。开发策略时，应充分考虑目标赛季的完整赛程、不同卡组与席位（0 席 / 1 席）下的泛化能力，以及面对未知对手的竞争力，而非仅针对固定陪练优化。

---

## 零、先做环境自检与补齐（动手前必做）

开始开发或验证前，先确认本地环境完整可用：

1. **确认仓库与虚拟环境**：检查当前是否位于 `CR-online-benchmark` 根目录且已激活 Python 3.12 的 `.venv`；若尚未克隆或缺少基础环境，先按 [README.md · 环境说明与本地配置](README.md#环境说明与本地配置) 协助完成初始化。
2. **执行一键自检**（若走 ONNX 训练赛道，先按第一节确认是在本机还是云端主机训练，并在目标主机上执行）：
   ```bash
   python workspace/doctor.py          # ONNX 训练加 --training；本机无 Docker 仅调可信代码加 --local
   ```
3. **补齐缺失项**：若输出存在 `MISSING`，严格按 `doctor.py` 打印的修复命令与 [环境配置说明](README.md#环境说明与本地配置) 逐项补齐（依赖包、JDK 21、CRForge 引擎、PPO_BASIC_128 锚点模型、Docker 评测与编译镜像）；涉及 `sudo` 或系统级安装前先列出命令征得用户同意。
4. **复检并跑通首局验证**：重跑同一 `doctor.py` 命令确认无 `MISSING`，再跑一局陪练对战验证全链路正常：
   ```bash
   python workspace/play.py --bot-a bots/weak --bot-b bots/mid   # 无 Docker 加 --local
   ```
   若因本机条件限制无法补齐某项，向用户明确说明已通过项、缺失项与对应影响后再继续。

---

## 一、开场确认（只问缺失项）

结合当前对话与工作目录判断以下信息，用户已给出的直接沿用：

1. **当前起点**：从零开发 ｜ 已有本地可运行作品准备打包 ｜ 已有站内作品想跨赛季迁移？
2. **目标赛季**：`S1`（固定 24 套卡组）｜ `S2`（全卡自组决斗）｜ `全部开放`（当前 S1 + S2，每季独立打包、验证并提交独立 PR；登录名、作品标识和赛道完全一致时，两季正式成绩自动汇总进双科总榜，S1 换回同次拟合的 weak 基准后与 S2 等权平均）？
3. **参赛赛道**（从零起步且未指定时问）：手写 C++20（`code`）｜ 训练 CPU ONNX 模型（`model`）？
   - **若选择 `model`（ONNX）赛道**：必须进一步向用户确认**训练使用本机还是云端主机（若使用云端主机，请用户提供连接方式及可用硬件信息）**，再开展环境自检与训练。
4. **投稿身份**：建包前确认 GitHub 登录名、作品标识，以及是否更新目标赛季的已有作品。可从用户已给出的信息、原 PR 或已有目录核对。更新时沿用原投稿目录，直接在其中修改。

按实际工作填写 `written_by`：人类独立完成策略与实现用 `human`，AI 独立完成用 `ai`，人和 AI 都参与策略设计或实现用 `human+ai`。AI 参与时填写实际模型版本（含思考档位，未知时如实注明）和工具。已有作品也按此次实际开发情况核对署名，保留原来源记录。

---

## 二、按需必读的共享参考（单向直达，不绕弯）

根据目标赛季和起点直接阅读对应客观文档，无需在多份路由文件间来回跳转：

| 资料类别 | 权威文档 | 何时阅读 |
| --- | --- | --- |
| **S1 赛季规则与牌池** | [seasons/s1-preview/README.md](seasons/s1-preview/README.md) · [CARDS.md](seasons/s1-preview/CARDS.md) | 参加 S1 时必读 |
| **S2 赛季规则与组牌** | [seasons/s2-deckbuild/README.md](seasons/s2-deckbuild/README.md) | 参加 S2 时必读 |
| **游戏机制、观测误区与协议** | [docs/reference/GAME_AND_PROTOCOL.md](docs/reference/GAME_AND_PROTOCOL.md) | 从零写策略或训练模型时必读（纯打包可跳过） |
| **本地工具链、实验与回放** | [docs/reference/TOOLS_AND_EVAL.md](docs/reference/TOOLS_AND_EVAL.md) | 测强、版本 A/B 对比、复盘回放或训练 ONNX 时查阅 |
| **正式赛制、预算与评分** | [docs/reference/RULES.md](docs/reference/RULES.md) | 核对详细资源上限、包体白名单与 BT 评分时查阅 |
| **社区合规、复用与申诉** | [docs/community/GOVERNANCE.md](docs/community/GOVERNANCE.md) | 改编第三方作品、查重复投稿或申诉复测时查阅 |

> **查卡牌防爆上下文铁律**：**严禁把任一赛季的 `cards_stats.json` 全文读入上下文**（约 365 KB）。C++ 查结构体字段用 `sed -n '/^struct Stats {/,/^};/p; /^struct Card {/,/^};/p' workspace/cpp/cards.hpp`，单卡 JSON 按需用脚本抽查（详见 [GAME_AND_PROTOCOL.md](docs/reference/GAME_AND_PROTOCOL.md#三查卡牌数据规范防爆上下文铁律)）。

---

## 三、按起点推进开发 / 迁移（四选一）

完成目标路径后，统一进入第四节「本地验收」与第五节「公开投稿（PR）」。

### 路径 1：从零开发手写 C++20（`code`）
1. **一键建包并静态预检**（以下为 AI 独立开发示例，替换登录名、作品标识、模型与工具，参加 S2 把 `s1` 换为 `s2`）：
   ```bash
   python workspace/scaffold.py s1 code alice__first \
     --written-by ai --model '实际模型版本与思考档位' --tool '实际工具名称'
   ```
   `scaffold.py` 会自动创建合规目录、`bot.cpp`、`meta.json`（S2 同步附带示例 `deck.json`）并通过静态预检。
2. **阅读接口**：查看 [workspace/cpp/cr_arena.hpp](workspace/cpp/cr_arena.hpp) 与 [GAME_AND_PROTOCOL.md](docs/reference/GAME_AND_PROTOCOL.md)。
3. **实现回调**：在 `bot.cpp` 中实现 `void init(int seat)` 与 `cr::Action decide(const cr::Observation& obs)`：
   - 用 `obs.own_y(y)` / `obs.is_own_side(y)` / `obs.own_row(row)` 处理 0/1 席纵向视角（`x`/`col` 不翻转）。
   - 手牌查 `cr::cards::find(id)` / `find_stats(id, form_code)`；场上单位用 `cr::cards::airborne(entity.name)` 与 `find_by_unit(entity.name)`（**切勿传 `native_data_global_id` 给 `find()`**）。
   - 调试日志一律写 `std::cerr`，**严禁向 `std::cout` 输出**；不要把官方 `cr_arena.hpp` / `cards.hpp` / `cr_main.cpp` 复制进投稿包，禁带模型权重。
4. **编译、对战与迭代**：按 [TOOLS_AND_EVAL.md](docs/reference/TOOLS_AND_EVAL.md) 用 `build.py` 编译、用 `play.py --summary --no-publish` 跑单局、用 `arena.py` 快速多陪练抽测或新旧版本 A/B 对比、用 `challenge.py` 测强、用 `inspect_replay.py`（支持 `--tick` / `--window` 查帧态势）复盘负局持续优化。S1 的本地估分和正式榜以原版 `strong = 0` 为基准。S1 可用 `challenge.py --candidate` 测试包括 Expert、Master 的六锚点赛程，其估分使用已定标锚点。

### 路径 2：从零训练 CPU ONNX 模型（`model`）
1. **确认训练主机、检查环境并建包**：先向用户确认是在**本机**还是**云端主机**训练（云端须先获取连接方式），再在目标主机上执行：
   ```bash
   python workspace/doctor.py --training
   python workspace/scaffold.py s1 model alice__model \
     --written-by ai --model '实际模型版本与思考档位' --tool '实际工具名称'
   ```
   如需安装训练依赖，参考 [workspace/templates/onnx/README.md](workspace/templates/onnx/README.md)。
2. **跑通最小端到端训练与导出示例**（见 [train_example.py](workspace/templates/onnx/train_example.py)，输出须为尚不存在的新目录）：
   ```bash
   python workspace/templates/onnx/train_example.py --workers 2 --output .runtime/scratch/onnx-example
   ```
   将自训 `bot.py` 与 `.onnx` 权重复制进 `scaffold.py` 建好的正式包 `$pkg`（S2 保留或替换为自己的 `deck.json` / `decks.json`，支持 `deck-<升序8卡ID>.onnx` 自动路由），并更新 `meta.json` 的 `weights_source` 与 `based_on`。
3. **构造完整特征与并行采样**：对照 [GAME_AND_PROTOCOL.md · 完整 `observe` 样例](docs/reference/GAME_AND_PROTOCOL.md#2-完整-observe-样例) 与 [TOOLS_AND_EVAL.md · ONNX 采样接口](docs/reference/TOOLS_AND_EVAL.md#四onnx-采样训练与导出接口) 使用 `PublicEnv` / `VectorPublicEnv` 采样训练；推理入口在 `start()` 内单线程初始化 ONNX Runtime CPU，严格满足 `768 MiB / 2 s 单步 / 75 s 整局 / ≤ 100 MiB 包体`。

### 路径 3：已有本地可运行作品直接打包
1. 核对目标赛季规则（[S1](seasons/s1-preview/README.md) / [S2](seasons/s2-deckbuild/README.md)）与 [RULES.md](docs/reference/RULES.md) 中的赛道包体白名单。
2. 从最新 `main` 新建分支，将作品放入唯一目录 `submissions/<s1或s2>/<GitHub登录名>__<作品标识>/`（若为 S2，放入 `deck.json` 或 `decks.json` 二选一；若为 S1，确保不含阵容文件）。
3. 补齐合规 `meta.json`（参考 [submissions/_example/](submissions/_example/)）后进入第四节验收。

### 路径 4：已有站内作品跨赛季迁移（冲刺双科总榜）
1. 从已有 PR 或仓库记录确认原作品的 **GitHub 登录名、作品标识、赛道（`code`/`model`）与原 commit SHA**（三者完全一致时系统才自动计算双科总榜，使用 weak 基准的 S1 换算分与 S2 正式分各占一半）。
2. **保留原赛季目录不动**，在目标赛季建同名目录（如从 `submissions/s1/alice__first/` 迁移至 `submissions/s2/alice__first/`），复制源码/权重并保留原许可证与来源声明。
3. 在新目录 `meta.json` 的 `based_on` 中写明原赛季、原 commit SHA 与本次跨季调整；按目标赛季要求适配阵容（**S1 → S2** 补齐 `deck.json` 或 `decks.json`；**S2 → S1** 移除阵容文件并确认策略通用适配 S1 全部 24 套牌）。
4. 仅针对新赛季目录完成第四、五节独立验证与独立 PR。

---

## 四、开发边界与本地验收

- **工作区边界**：策略开发与测试请限定在当前仓库工作区内，不访问工作区外的无关文件；**严禁修改任何裁判、引擎、SDK、官方 BOT、赛季配置、测试或工作流文件**（PR 仅允许改动这一个投稿目录）。
- **核心运行预算提醒**（完整细节见 [RULES.md](docs/reference/RULES.md)）：
  - `code`：`1 CPU / 192 MiB / 16 进程`，启动 `15 s`、单步 `200 ms`（建议 P95 `< 15 ms`）、整局 `40 s`；包体 `≤ 32 文件 / 1 MiB`。
  - `model`：`1 CPU / 768 MiB / 48 进程`，启动 `30 s`、单步 `2 s`（建议中位 `< 50 ms`）、整局 `75 s`；包体 `≤ 256 文件 / 100 MiB`，禁带 `requirements.txt` 与 Git LFS 指针。
  - 双赛道通用：单局前 `14` 次单步超时降级为 `wait()`，第 `15` 次判 `timeout_limit` 负。
- **可选耗时记录**：如果希望自行记录开发里程碑与快照，可在动手前运行 `python workspace/timer.py start "$pkg"`，收尾运行 `finish`（产物均在 `.runtime/timer/`，勿提交进投稿包）。
- **填写元数据并冻结作品包**：补齐 `meta.json`（`track`、`name`、`entrypoint`、`method`、`code_source`、`weights_source`、`license`、`written_by`、`model`、`tool`、`based_on`、`description`）及可选 `NOTES.md`（≤ 64 KiB）。按 [社区投稿与运营规则](docs/community/GOVERNANCE.md) 如实声明复用来源及版本，保留所需 `LICENSE` / `NOTICE`，清理令牌、隐私和本机绝对路径。S2 同一作者每条赛道限 1 个在榜作品，更新沿用原目录。核对后固定所有拟投稿文件。
- **对冻结包验收**：下例以 `alice__first` 为例。无 Docker 且只运行自己编写的可信代码时，可仅在 smoke 和 challenge 两行加 `--local`，并在汇报中注明。静态预检省略该参数。
  ```bash
  pkg=submissions/s1/alice__first
  python workspace/check.py "$pkg" --author alice
  python workspace/check.py "$pkg" --author alice --smoke
  python workspace/challenge.py "$pkg" --fast --workers 2  # 去掉 --fast 跑推荐的标准档
  ```
  按顺序运行，前一步通过后再继续。检查 `summary.md` 中的胜负、故障、超时、延迟分位数、满费溢出、技能闲置与弱势卡组回放。任何包内文件有改动，都要重新冻结并重跑静态预检、smoke 和 challenge，再提交该版本。

---

## 五、公开投稿（Pull Request）与社区合规

1. **先汇报、获明确同意后再推送 PR**：
   - 向用户完整展示：改动文件清单、`meta.json`、可选的 `deck.json`/`decks.json`、许可证、本地体检结果、`summary.md` 证据，以及按 [PR 模板](.github/PULL_REQUEST_TEMPLATE.md) 起草的 PR 标题与正文。PR 正文摘录本地体检和测强的数据，省略本机回放链接。
   - 获得用户明确同意后，仅提交这一个投稿目录，推送至用户的 Fork，向 `Sterling-Wong/CR-online-benchmark` 的 `main` 发起 PR（使用 `gh` 时用 `--body-file` 指向仓库外正文文件；若无 `gh`，给出创建 PR 链接、标题与正文供用户一键提交）。
2. **回报与后续**：若向原 PR 推送新 commit，提醒维护者重新审核并添加 `benchmark-approved`（旧标签仍在时先移除）。合并前确认最新提交的资格赛已归档。贴出 PR 地址，并说明 PR 打开后会先运行静态预检，维护者审核当前 commit 并打上 `benchmark-approved` 标签后自动触发云端隔离评测；评测结束后可按 commit 查询状态、回执与公开回放。评论与 Issue 也须经用户同意后发表。
