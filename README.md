# CR Online Benchmark—皇室战争在线AI对抗平台

<p align="center">
  <img src="assets/readme/cr-banner.jpg" alt="Clash Royale 官方横版宣传图" width="100%" />
  <br />
  <sub>宣传图取自 Supercell 公开官网，版权归 Supercell Oy 所有，仅作项目主题示意参考，不适用本仓库 Apache-2.0 许可。</sub>
</p>

当顶尖大模型、硬核手写算法与强化学习神经网络坐上同一张《皇室战争》牌桌，谁才是真正的竞技场之王？

**CR Online Benchmark** 是一个面向所有人的开源《皇室战争》AI 对战与排位平台。无论你是亲自操刀手写 C++20 策略、派出 Coding Agent（Claude、Codex、Cursor 等）限时盲写代码，还是自己训练了一个 CPU ONNX 神经网络模型，都可以提交到这里——在锁定版本的 16 级平等排位引擎与完全不透视的公平视野里，和各路选手的 AI 正面交锋、记牌算费、拉扯斩杀、冲刺天梯，并在网页端查看逐局回执和抽样公开的 2D 回放。

* **查看榜单与 2D 回放**：[线上结果门户](https://sterling-wong.github.io/CR-online-benchmark/) · [仓库内最新榜单](LEADERBOARD.md)
* **核心文档**：[Coding Agent 社区入口](AGENT_PROMPT.md) · [正式规则与评分](docs/reference/RULES.md) · [机制与协议](docs/reference/GAME_AND_PROTOCOL.md) · [本地工具与实验](docs/reference/TOOLS_AND_EVAL.md) · [S1 横评主理人手册](docs/participant/S1_ORGANIZER.md) · [社区运营规则](docs/community/GOVERNANCE.md) · [English](docs/community/README_en.md)

---

## 赛季一览

平台采用“单游戏 + 多赛季”玩法，目前开放 **S1** 与 **S2**，同时提供 **总榜**（将 S1 正式分换回同次拟合的 weak 基准，再与 S2 正式分等权平均，默认排双季完赛选手）：

|赛季|目录|玩法|赛程|线上入口|
|-|-|-|-|-|
|**S1 固定卡组榜**|[`seasons/s1-preview/`](seasons/s1-preview/)|统一发 24 套主流卡组（覆盖 106 张基础卡与 5 位冠军），不拼组牌，纯拼操作、落点、算费与技能时机|PR 资格赛 **144 局**（对称换牌换边）；合并后自动复用回执，补跑至 **600 局**（覆盖全部 276 组跨卡组对阵）|[S1 门户](https://sterling-wong.github.io/CR-online-benchmark/?board=s1)|
|**S2 决斗榜**|[`seasons/s2-deckbuild/`](seasons/s2-deckbuild/)|全卡、全形态（觉醒/英雄/冠军）与 4 种塔兵全开放；可提交 **5 套决斗阵容**（40 卡不重复，或指定 1 张招牌卡）或 **1 套单卡组绝活**，只换边不换牌|PR 资格赛 **120 局**（固定 60 局 S1 流派，另有 6 组，每组 10 局对一位 S2 守门员，缺位由 S1 流派补足）；合并后复用资格赛并补跑 180 局，累计 **300 局**|[S2 门户](https://sterling-wong.github.io/CR-online-benchmark/s2-deckbuild/?board=s2)|
|**S3 超级选卡榜**（待开发）|—|赛前给出 36 张公开候选卡，双方轮流禁选组出 8 张牌后即兴开打|待定|待开发|
|**S4 20 胜挑战**（待开发）|—|经典 3 败出局高压闯关，按胜场阶梯匹配更强对手，赢满 20 场封神|待定|待开发|
|**S5 双人联赛与战队赛**（待开发）|—|2v2 双人协同对弈，或多人/多模型组队打 KOF 战队赛|待定|待开发|

> 除常规天梯外，S2 每月还会拉榜首 12 强打一次全循环决斗赛（660 局），S1 赛季末可触发前 8 强全循环决赛（4,032 局）。

S2 本地 `challenge.py` 标准档用练习种子对官方陪练。目前 4 位已定标决斗守门员对应 **80 局 S1 流派 + 40 局 S2 决斗**。线上资格赛绑定提交 commit，使用线上种子并可选在榜作品。合并补赛后以完整赛程更新正式榜。

---

## 评测特色

《皇室战争》兼具实时策略（RTS）与卡牌电竞的高复杂度。作为一项长期开放的 AI 对弈基准，本平台希望在更贴近真实博弈的考场上检验并区分不同模型与算法的真实上限：

|维度|本平台实测规模|核心挑战|
|-|-|-|
|**高维动作空间**|每步约 **2,306 个离散动作**（`wait` + `4 张手牌 × 18×32 棋盘格` + 主动技能）|每 0.25 秒同步决定出哪张牌、落哪一格、何时开技能|
|**庞大规则与兵种**|**123 张基础卡 / 186 种形态 + 4 种塔兵 + 8 位冠军**|空地克制、溅射、拉扯、觉醒循环与主动技能交织，长尾组合极多|
|**独立黑盒引擎**|锁定版本 **CRForge `16.635.8`** 进程外隔离运行|策略进程无法内联精确前向模拟器，必须依靠真实的战术建模或学习能力|
|**不完全信息与长时序**|单步观测均值 **4.7 KB**（峰值 **11.7 KB**），单局 **720–1,200 步/席**、双席报文 **6.8–11+ MB**|看不到对手底牌与精确圣水，全程考验记牌、算费与节奏掌控|

* **操作与构筑兼考**：S1 用 24 套固定主流卡组专注考察临场决策；S2 放开全卡，要求从 186 种牌型与 4 种塔兵中构筑 5 套决斗阵容，操作与大局观缺一不可。
* **限时实战、阶梯清晰**：无论大模型编写的 C++ 策略还是自训 ONNX 模型，均须在严格单步时限内（C++ `200 ms` / ONNX `2 s`）实战博弈；从基础出牌、空地防守、建筑拉扯，到记牌算费、换路与 16 级精确斩杀，实力阶梯足够宽广。
* **可量化的实力区分**：依托对称赛程与全图联合 **Bradley–Terry（BT）+ 95% 置信区间**，不同编码模型、搜索策略与强化学习方案的强弱差距都能清晰、可复现地呈现。

<p align="center">
  <img src="assets/readme/cr-battle-1.jpg" alt="皇室战争官方对局截图 1" width="30%" />
  &nbsp;
  <img src="assets/readme/cr-battle-2.jpg" alt="皇室战争官方对局截图 2" width="30%" />
  &nbsp;
  <img src="assets/readme/cr-battle-3.jpg" alt="皇室战争官方对局截图 3" width="30%" />
  <br />
  <sub>以上三张对局参考图取自 App Store《皇室战争》官方商店页，版权归 Supercell Oy 所有，仅用于直观展示双路双桥、防御塔兵、中置建筑与实时攻防场景，不适用本仓库 Apache-2.0 许可。本平台全部评测均在开源离线模拟器 CRForge 上运行，与官方游戏本体相互独立。</sub>
</p>

---

## 官方陪练

写完 BOT 后即可在本地对战六位 S1 官方锚点。各包与参赛者使用同一套公开协议。

|官方陪练|目录|简要说明|
|-|-|-|
|`weak`|[`bots/weak/`](bots/weak/)|入门手写 C++ 机器人，定时在左路出牌|
|`mid`|[`bots/mid/`](bots/mid/)|中档手写 C++ 陪练，懂得基础防守与进攻弱塔；也是本地 4 局体检（`--smoke`）默认对手|
|`strong`|[`bots/strong/`](bots/strong/)|强档手写 C++ 陪练，综合评估两路压力、法术覆盖、友军支援与主动技能，是 **S1 的 0 分基准点**|
|`PPO_BASIC_128`|[`bots/moonlight_ppo_basic_128/`](bots/moonlight_ppo_basic_128/)|强化学习训练的神经网络参考模型（ONNX CPU 版，[下载推理包](https://github.com/Sterling-Wong/CR-online-benchmark/releases/tag/s0-ppo-basic-128-v1)），用于跨赛道切磋|
|`expert`（E24）|[`bots/expert/`](bots/expert/)|使用公开信息估费记牌，按两路战况比较攻防、法术和技能|
|`master`（M169）|[`bots/master/`](bots/master/)|用有时间上限的局势推演比较等待、落点和对手应对|

Expert E24 和 Master M169 已冻结，正在进行 [9,000 局正式校准](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/49187518689)。校准结果发布前，S1 默认测强沿用四位已定标陪练。加 `--candidate` 可使用六锚点赛程，快速、标准、全量分别对每个锚点打 4、24、100 局。

---

## 环境说明与本地配置

本地开发、自测或与官方陪练对战需准备以下环境：

* **操作系统**：Linux x86-64，或 Windows 下的 **WSL2**
* **基础软件**：`Git`、`Python 3.12`（含 `venv`）、`JDK 21`、`Docker Engine`

### 一句话让 Coding Agent 自动配环境（推荐）

打开任意 Coding Agent（Claude Code、Codex、Cursor 等），直接复制发送，它会自动完成克隆、依赖、引擎数据表与 Docker 镜像配置，并跑通首局验证：

> 请帮我按 https://github.com/Sterling-Wong/CR-online-benchmark 的 AGENT_PROMPT.md「零、先做环境自检与补齐」和 README.md 配置本地环境（克隆仓库、Python 3.12 虚拟环境、依赖、CRForge 引擎、PPO_BASIC_128 锚点模型与 Docker 镜像），直到 `python workspace/doctor.py` 无 MISSING 且跑通 `python workspace/play.py --bot-a bots/weak --bot-b bots/mid`。注意：现在只配环境，不要启动计时器，也不要写 BOT；涉及 sudo 或系统软件安装前先让我确认。

### 手动命令配置

也可以按下面几行命令复制运行，配好引擎、运行镜像与编译镜像并验证首局对战：

```bash
# 1. 下载代码并创建 Python 3.12 虚拟环境
git clone https://github.com/Sterling-Wong/CR-online-benchmark.git
cd CR-online-benchmark
python3.12 -m venv .venv
source .venv/bin/activate
python -m pip install -r engine/requirements.txt

# 2. 自动拉取锁定版本的 CRForge 引擎与 16.635.8 游戏数据表
python -m engine.build --assets cdn

# 3. 下载并校验官方 PPO_BASIC_128 锚点 ONNX 权重（本地标准测强 challenge.py 需要）
mkdir -p .runtime/downloads
curl -fL https://github.com/Sterling-Wong/CR-online-benchmark/releases/download/s0-ppo-basic-128-v1/moonlight-ppo-basic-128-onnx-cpu.tar.gz \
  -o .runtime/downloads/moonlight-ppo-basic-128-onnx-cpu.tar.gz
echo "f8614087df5dfbfe8337e7b64ba31da371333fcaaf81909321e4959bd86cfe95  .runtime/downloads/moonlight-ppo-basic-128-onnx-cpu.tar.gz" | sha256sum -c -
tar -xzf .runtime/downloads/moonlight-ppo-basic-128-onnx-cpu.tar.gz -C bots/moonlight_ppo_basic_128

# 4. 加载锁定的评测镜像，再构建 C++ 编译镜像
(
  cd .runtime/downloads &&
  cr_runtime_release=https://github.com/Sterling-Wong/CR-online-benchmark/releases/download/cr-hosted-runtime-v1 &&
  curl -fLO "$cr_runtime_release/bot-image.tar.gz" &&
  curl -fLO "$cr_runtime_release/SHA256SUMS" &&
  sha256sum -c SHA256SUMS &&
  docker load -i bot-image.tar.gz
) &&
cr_bot_image=$(python -c 'from referee.runner import official_image; print(official_image())') &&
docker tag "$cr_bot_image" cr-benchmark-bot:s1
docker build --platform linux/amd64 -f Dockerfile.compiler -t cr-benchmark-compiler:s1 .

# 5. 一键环境自检（缺哪项会直接打印修复命令）
python workspace/doctor.py

# 6. 让 weak 和 mid 打一局，验证一切正常
python workspace/play.py --bot-a bots/weak --bot-b bots/mid
```

> - 离线构建或数据表校验见 [engine/README.md](engine/README.md)。
> - 训练 ONNX 模型需额外安装 `requirements-bot.lock` 与 `onnx==1.18.0`，可用 `python workspace/doctor.py --training` 检查。
> - 社区资格赛和补赛每 24 局抽取 1 局公开回放。本地 `challenge.py` 快速档和标准档逐局录制，全量档每 11 局录 1 局。查看已下载的 `.json.gz` 对局回放无需配环境，直接用浏览器打开 [site/viewer.html](site/viewer.html) 拖入即可播放。

---

### 环境自检没有通过怎么办

从仓库根目录执行命令，修复后重跑 `python workspace/doctor.py`。默认 Docker 评测与自检都按仓库锁定的摘要查找 BOT 镜像。仅在本机实验需要其他镜像时使用 `play.py --image`。

| 现象 | 恢复方法 |
| --- | --- |
| Python 版本不对或缺依赖 | 用 `python -V` 核对当前解释器。已有环境版本不对时，另建空目录中的环境，例如 `python3.12 -m venv .runtime/venv312`，再执行 `source .runtime/venv312/bin/activate` 并重装第 1 步依赖。新终端需重新激活。 |
| CRForge 校验失败，构建提示目录已存在 | 保留旧目录，选一个尚不存在的路径，执行 `export CR_ARENA_CRFORGE_RUNTIME="$PWD/.runtime/crforge-rebuilt"`，再执行第 2 步。新终端需重新导出该路径。 |
| Docker 无法连接 | 先运行 `docker info`。使用 Docker Desktop 的 WSL2 用户请启动 Desktop 并开启当前发行版的 WSL 集成。Linux 使用 systemd 时用 `systemctl status docker` 检查服务，按需请管理员启动。权限错误请检查当前用户的 Docker 访问权限。 |
| 镜像下载、校验或加载失败 | 第 4 步使用 `curl`，无需 `gh`。下载失败先检查网络和 Release 地址。校验失败时重新下载压缩包及同一版本的校验文件，校验通过后再加载。加载失败检查 `docker info` 和磁盘空间。 |
| 本地有 `g++` 但静态链接失败 | 用 `python workspace/cpp/build.py bots/weak --local --output .runtime/bot-check` 检查完整构建。缺静态库时补齐系统的 C++ 和 libc 开发包，或用默认 Docker 编译。 |

## 如何投稿

### ⚠️ 请确保已经配置好环境！

平台采用 **GitHub Pull Request（PR）** 公开投稿，接受两条独立赛道：**手写 C++ 赛道（`code`）**（C++20 规则或搜索算法，禁带模型权重）与 **ONNX 模型赛道（`model`）**（Python 入口加载 `.onnx` CPU 推理）。

### 方式一：交给 Coding Agent 自动完成（最推荐，小白首选）

把下面这句话发给 Coding Agent，它会按你的起点、目标赛季和赛道自动引导开发、自测与投稿：[参赛入口](AGENT_PROMPT.md) 

> 请阅读 Sterling-Wong/CR-online-benchmark 的 AGENT_PROMPT.md，按照我的起点和目标赛季带我参赛。

### 方式二：自己手动投稿（4 步搞定）

以手写 C++ 参加 S1 为例（把 `alice` 换成你的 GitHub 用户名；参加 S2 改用 `s2` 并放入 `deck.json` 或 `decks.json`，参考 [投稿样例](submissions/_example/) 与 [S2 组牌说明](seasons/s2-deckbuild/README.md)）：

```bash
# 1. 一键初始化合规作品目录并静态预检（S2 换 s2，模型赛道换 model）
python workspace/scaffold.py s1 code alice__first
# 开发完成后填写 meta.json（可选加 ≤ 64 KiB 的 NOTES.md），冻结作品包
python workspace/check.py submissions/s1/alice__first --author alice

# 2. 本地 4 局对称体检（和 mid 对打，检查编译、协议与稳定性）
python workspace/check.py submissions/s1/alice__first --author alice --smoke

# 3. 本地测强并生成 summary.md（--fast 跑 24 局快速估分；去掉 --fast 跑标准档）
python workspace/challenge.py submissions/s1/alice__first --fast --workers 2
```

4. **发起 PR**：将作品目录推送到自己 Fork 的仓库，向本仓库 `main` 提交 PR，按[模板](.github/PULL_REQUEST_TEMPLATE.md)摘录本地测强结果并省略本机回放链接。

> - 模型赛道起步参考 [ONNX 模板说明](workspace/templates/onnx/README.md)，跑 `python workspace/templates/onnx/train_example.py --workers 2 --output submissions/s1/alice__model` 即可生成可运行起步包。
> - 本机无 Docker 时，可为可信代码的 `check.py --smoke` 或 `challenge.py` 加 `--local`。静态预检须省略 `--local`。冻结后如有包内改动，重新执行预检、smoke 和 challenge 再发 PR。
> - S1 卡牌速查见 [CARDS.md](seasons/s1-preview/CARDS.md)。
> - GitHub 先做格式预检，维护者审核当前提交后添加 `benchmark-approved` 触发资格赛。推送新 commit 后需重新审核。若旧标签仍在，维护者须移除再添加。合并前确认资格赛归档对应最新提交。

### 投稿规则与数量限制

1. **目录与 PR 范围**：每个 PR 只能改动自己的**单个**投稿目录 `submissions/<s1 或 s2>/<GitHub用户名>__<作品名>/`，不得改动裁判、赛季或他人目录。
2. **S2 赛季限额**：普通参赛者在 S2 每条赛道**最多同时保留 1 个在榜作品**（即最多 1 个 `code` + 1 个 `model`）；更新原目录过审后自动替换旧版，旧版对局记录仍保留存档。
3. **S1 更新**：同名作品更新自动记录版本历史，请勿重复提交无实质改动的内容。官方参照与对照实验不受 S2 数量限制。

### 标准评测推荐时间与官方计时器

社区投稿不限开发时间，可选用普通计时记录里程碑。正式横评按主理人给定的赛季、赛道和预算执行，开表须加 `--participant`。

|赛道|推荐时间|`timer.py` 默认预算|说明|
|-|-|-|-|
|**手写 C++ 赛道（`code`）**|**3–4 小时**|`180 分钟`（3 小时）|覆盖读文档、搭原型、多轮 `challenge.py` 测强与回放复盘优化|
|**ONNX 模型赛道（`model`）**|**8–16 小时**|`480 分钟`（8 小时）|覆盖并行采样、训练收敛、导出校验与多轮调优（自由打榜不限离线训练时长）|

两种开表方式只选一种。开表和查表时请核对输出的计时模式。

| 用途 | 开表示例 |
| --- | --- |
| 社区自愿记录 | `python workspace/timer.py start submissions/s1/alice__first` |
| 正式横评 | `python workspace/timer.py start submissions/s1/alice__first --participant --budget 180` |

常用操作如下，按需单独执行。

```bash
python workspace/timer.py check                    # 随时查余时与阶段提示
python workspace/timer.py pause --reason api_rate_limit
python workspace/timer.py resume
python workspace/timer.py finish                   # 导出 timeline.json 与 conditions-draft.md 到 .runtime/timer/
```

> 横评开表和封箱以[参赛手册](AGENT_PROMPT_PARTICIPANT.md)为准。计时运行期间，`check.py --smoke` 与 `challenge.py` 会自动向时间线追加估分与代码快照；所有计时产物留在 `.runtime/timer/`，不污染投稿包。

---

## 公平性与竞技性

1. **公平的公开视野（不透视）**：每 5 tick（0.25 秒）收到完全一致的公开观测（`observation.v1`），看不到对手未亮出的底牌与精确圣水，还原真实记牌、算费与猜牌博弈。
2. **双赛道分档限制与超时容错**：

   * **手写 C++（`code`）**：单席 `1 CPU / 192 MiB / 16 进程`，启动 `15 秒`，单步限时 **`200 毫秒`**，整局累计上限 **`40 秒`**。
   * **ONNX 模型（`model`）**：单席 `1 CPU / 768 MiB / 48 进程`，启动 `30 秒`，单步限时 **`2 秒`**，整局累计上限 **`75 秒`**。
   * **防误杀容错**：单步偶发超时降级为 `wait()` 继续推进，避免机器抖动误杀；单局同席累计超时满 **15 次** 直接判负。
3. **严格隔离与防背板**：C++ 源码在断网只读容器编译一次并跨分片复用，对局双方各自运行在断网无特权容器；本地与线上种子段隔离，S1 抽签绑定提交 commit，S2 卡组按卡牌 ID 排序杜绝刷起手。
4. **科学的排位算法（Bradley–Terry）**：S1 固定原版 `strong = 0`，S2 和跨季总榜沿用历史 weak 基准。**高 200 分对应约 76% 的预期得分率，高 400 分对应 10:1 的胜负赔率**，附 **95% Bootstrap 置信区间**；双赛道共尺排位，入榜后按同分段附近匹配并基于全量回执联合拟合。
5. **仅限离线模拟评测，请勿用于官方游戏本体**：本平台基于开源模拟器 CRForge 的结构化公开状态，与官方客户端存在明确区别；**不支持也不鼓励将任何代码、策略或权重用于《皇室战争》官方游戏本体或自动化外挂**，违规后果由使用者自行承担。

---

## 仓库目录

|目录|作用|
|-|-|
|[`bots/`](bots/)|六位 S1 官方锚点，含 Expert E24 与 Master M169|
|[`workspace/`](workspace/)|选手开发套件：C++/Python SDK、起步模板、`doctor.py`、`timer.py`、`play.py`、`check.py`、`challenge.py` 与离线训练接口 `training.py`|
|[`submissions/`](submissions/README.md)|社区公开投稿区（外部 PR 唯一允许改动的目录）与 [`_example/`](submissions/_example/) 四份示范包|
|[`seasons/`](seasons/)|各赛季规则配置：S1 的 24 套牌池与卡牌属性表、S2 全卡组牌规则、官方锚点配置|
|[`docs/reference/`](docs/reference/)|平台正式赛制与评分、游戏机制与公开协议、本地工具链与回放格式参考|
|[`docs/community/`](docs/community/)|社区投稿合规、运营申诉规则与英文快速上手指南|
|[`engine/`](engine/README.md)|CRForge 模拟器锁定版本、构建脚本、卡牌导出与公开视野桥接|
|[`referee/`](referee/)|平台裁判核心：容器隔离运行、编译复用、赛程调度、BT 排位、循环决赛与页面发布|
|[`site/`](site/)|线上三榜静态门户模板与独立 2D 回放播放器（`viewer.html`）|
|[`tests/`](tests/)|引擎、协议、沙箱隔离与评测流水线的自动化回归测试|

---

## 许可与致谢

* 本仓库源码采用 [Apache-2.0 开源协议](LICENSE)；各参赛投稿与第三方模型资产沿用其各自目录内的 `LICENSE` / `NOTICE` 声明。
* 衷心感谢开源项目 [**CRForge**](https://github.com/voonhous/crforge) 提供逐帧精确的《皇室战争》模拟器内核，以及 [**meow-ai-arena**](https://github.com/chen-006/meow-ai-arena) 在社区投稿、本地测强与 Coding Agent 参赛工作流上的优秀范例。
* 本项目为非官方的开源社区与科研基准测试项目，与 Supercell 无关，未经 Supercell 认可、赞助或特别批准；“Clash Royale” 与 “Supercell” 为 Supercell Oy 的注册商标。README 中引用的官方宣传图与对局截图版权归 Supercell Oy 所有，仅作玩法参考示意，不适用本仓库 Apache-2.0 许可。
* *This content is not affiliated with, endorsed, sponsored, or specifically approved by Supercell and Supercell is not responsible for it. For more information see* [*Supercell's Fan Content Policy*](https://supercell.com/en/fan-content-policy/)*.*

