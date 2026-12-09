# CR Online Benchmark · 皇室战争 AI 对抗基准

[English](README_en.md) · [正式榜单](LEADERBOARD.md) · [投稿样例](submissions/_example/)

用 `python workspace/doctor.py` 检查环境。四局体检后运行 `python workspace/challenge.py submissions/<登录名>__<作品> --fast --workers 2`，标准档省略 `--fast`。S1 的 144 局资格赛和 S2 的 120 局资格赛均复用于合并后的正式榜。

> 首先特别感谢开源项目 **[CRForge](https://github.com/voonhous/crforge)**（Apache-2.0）。本项目全部本地自测与线上隔离评测均由 CRForge 的《皇室战争》逐帧精确模拟器驱动；社区投稿与 Coding Agent 参赛工作流参考了 **[meow-ai-arena](https://github.com/chen-006/meow-ai-arena)** 的设计思路。

在这里，参赛 BOT 使用同一套《皇室战争》引擎与公平席位视野。**手写 C++ 赛道（`code`）** 接受规则与搜索算法，**ONNX 模型赛道（`model`）** 使用 Python 和 ONNX Runtime CPU。两条赛道各有评测预算和官方陪练，可以按提交版本查看逐局回执与 2D 回放。

- **线上结果与 2D 回放**：[S1 固定牌池结果页](https://sterling-wong.github.io/CR-online-benchmark/) · [S2 自组牌结果页](https://sterling-wong.github.io/CR-online-benchmark/s2-deckbuild/)

---

## 赛季与官方基线一览

| 赛季 | 目录 | 玩法与规则 | 线上结果页 |
| --- | --- | --- | --- |
| **S1 固定卡组** | [`seasons/s1-preview/`](seasons/s1-preview/) | 平台发牌（24 套正式牌池 `p01`–`p24`），考察出牌、落点、时机与应对 | [S1 页面](https://sterling-wong.github.io/CR-online-benchmark/) |
| **S2 自组牌** | [`seasons/s2-deckbuild/`](seasons/s2-deckbuild/) | 在投稿目录放一份 `deck.json` 或 `decks.json` 参加单套或五套决斗，沿用同协议与预算 | [S2 页面](https://sterling-wong.github.io/CR-online-benchmark/s2-deckbuild/) |

官方陪练和参考 BOT 均使用同一套公开协议。

| 官方 BOT | 目录 | 说明 |
| --- | --- | --- |
| C++ · weak | [bots/weak](bots/weak/) | 间隔出牌，沿左路推进，适合首次联调 |
| C++ · mid | [bots/mid](bots/mid/) | 防守入侵单位，进攻较弱的敌塔。手写赛道默认陪练 |
| C++ · strong | [bots/strong](bots/strong/) | 评估两路压力、法术覆盖和友军支援，选择落点 |
| ONNX 示例 | [`workspace/templates/onnx/`](workspace/templates/onnx/) | 模型赛道试跑陪练与投稿模板 |
| `PPO_BASIC_128` | [`bots/moonlight_ppo_basic_128/`](bots/moonlight_ppo_basic_128/) | 神经网络基线（[独立下载 CPU ONNX 推理包](https://github.com/Sterling-Wong/CR-online-benchmark/releases/tag/s0-ppo-basic-128-v1)） |

---

## 快速上手

### 1. 只想看结果与回放

在 [S1 线上结果页](https://sterling-wong.github.io/CR-online-benchmark/) 或 [S2 线上结果页](https://sterling-wong.github.io/CR-online-benchmark/s2-deckbuild/) 选择「手写 C++」或「ONNX 模型」，即可按开发方式和提交版本筛选战绩并播放 2D 回放。带有两个不同赛道标记的场次显示在「跨赛道对照」，未标注赛道的记录可从「历史与未分类」查询。固定牌池原称 S0，旧记录可在 S1 页面查询，沿用原回执 ID 和发布资产。

如果已经下载了单局回放文件，也可以直接用浏览器打开 [独立播放器](site/viewer.html)（格式说明见 [REPLAY_FORMAT.md](REPLAY_FORMAT.md)）。本地跑完对局后想逛结果页，运行：

```bash
python -m referee.records --site results/s1-preview
python -m http.server 8000 --bind 127.0.0.1 --directory results/s1-preview
```

### 2. 首次搭建本地裁判与试跑

需要 **Linux x86-64 或 WSL2**，提前安装 Git、Python 3.12（含 `venv`）、JDK 21 和 Docker Engine。首次构建会自动拉取锁定版本的 CRForge 并生成 `16.635.8` 数据表（离线构建与资产校验见 [engine/README.md](engine/README.md)）：

```bash
git clone https://github.com/Sterling-Wong/CR-online-benchmark.git
cd CR-online-benchmark
python3.12 -m venv .venv
source .venv/bin/activate
python -m pip install -r engine/requirements.txt
python -m engine.build --assets cdn
docker build --platform linux/amd64 -t cr-benchmark-bot:s1 .
docker build --platform linux/amd64 -f Dockerfile.compiler -t cr-benchmark-compiler:s1 .
python workspace/play.py --bot-a bots/weak --bot-b bots/mid
```

最后一条命令让 weak 在 A 席对阵 B 席的 mid，输出胜方（`0` 为 A 席、`1` 为 B 席、`null` 为平局）、皇冠数、终局 tick 与回执摘要。结果保存在 `results/s1-preview/`，相同输入重跑会直接复用已有回执。只试跑模型赛道时只需 BOT 镜像，双方可指定 `workspace/templates/onnx`。

### 3. 写自己的 BOT

手写赛道将 C++ 模板复制为 `bot.cpp`，在官方封装提供的 `init()` 和 `decide()` 里写策略。将 `alice` 换成你的 GitHub 登录名，按实际情况修改展示名、源码来源及许可。

```bash
mkdir -p submissions/alice__first
cp workspace/cpp/template.cpp submissions/alice__first/bot.cpp
cp submissions/_example/s1-code/meta.json submissions/alice__first/meta.json
python workspace/cpp/build.py submissions/alice__first --output /tmp/alice-first
python workspace/check.py submissions/alice__first --author alice --smoke
```

模型赛道复制 [ONNX 模板](workspace/templates/onnx/README.md)。

```bash
cp -r workspace/templates/onnx submissions/alice__model
python workspace/check.py submissions/alice__model --author alice --smoke
```

调试自己编写的代码时可使用 `--local`。宿主模式需要 C++20 编译器和静态标准库，模型 BOT 需要同版本 Python 及相应运行依赖。

- 规则、资源预算与 `meta.json` 字段见 [RULES.md](RULES.md)
- 进程协议、真实 `observe` 样例与落点位图见 [PROTOCOL.md](PROTOCOL.md)
- S1 卡牌 ID、费用、觉醒与技能见 [S1 卡牌速查](seasons/s1-preview/CARDS.md)
- 离线训练接入公开环境见 [workspace/training.py](workspace/training.py)

---

## 来投稿

欢迎提交你的 BOT，无论是自己手写、让 AI 编写、在官方基线上改进，还是自己训练的 ONNX 模型。

**最快的办法（交给 Coding Agent）**：把下面这句话发给 Claude Code、Codex、Cursor 等助手，它会按步骤帮你检查环境、本地体检并在你确认后提交 Pull Request：

```text
请阅读 https://github.com/Sterling-Wong/CR-online-benchmark/blob/main/AGENT_PROMPT.md 里的“提示词 A”，按它的步骤帮我投稿。
```

还没有作品、想让 AI 从零写一个并提交的，用同一个文件里的 **“提示词 B + 提示词 A”**（全文见 [AGENT_PROMPT.md](AGENT_PROMPT.md)）。

**自己动手只需 3 步**：

1. Fork 本仓库，在 `submissions/<GitHub登录名>__<作品标识>/` 放入源码和 `meta.json`，填写 `track`。模型赛道同时提交 ONNX 权重，S2 同时提交单套或五套卡表。
2. 提交前运行本地隔离体检（无 Docker 时可给自己写的代码加 `--local`）：
   ```bash
   python workspace/check.py submissions/alice__first --author alice --smoke
   ```
3. 确认 Git 改动只包含你这一个投稿目录，发起 Pull Request。

**提交后会发生什么**：GitHub Actions 会先自动运行源码与格式预检；维护者审查当前 commit 并加上 `benchmark-approved` 标签后，GitHub 托管的 Ubuntu runner 会在隔离 Docker 容器中完成对局，并自动把状态、回执与回放发布到 GitHub Pages。来源声明、撤榜、复测与申诉流程见 [COMMUNITY.md](COMMUNITY.md)。

---

## 仓库目录里有什么

| 路径 | 内容 |
| --- | --- |
| [`engine/`](engine/README.md) | CRForge 锁定提交、Java 桥接补丁、资产清单与公开视野投影 |
| [`referee/`](referee/) | 可信裁判：进程协议驱动、Docker 隔离运行器、PR 预检、回执与发布脚本 |
| [`seasons/`](seasons/) | 赛季配置、S1 24 套牌池与 [卡牌速查](seasons/s1-preview/CARDS.md)、[S2 自组牌规则](seasons/s2-deckbuild/README.md) |
| [`bots/`](bots/) | weak、mid、strong 三档 C++ 基线及 PPO 模型 |
| [`workspace/`](workspace/) | C++ 与 Python SDK、手写与 ONNX 模板、`play.py`、`check.py` 与 `training.py` |
| [`submissions/`](submissions/README.md) | 社区公开投稿目录（外部 PR 唯一允许改动的目录） |
| [`site/`](site/) | 静态结果门户模板与独立 2D 回放播放器（`viewer.html`） |
| [`tests/`](tests/) | 引擎回归、协议契约、沙箱隔离与 [阶段 1](tests/STAGE1.md) / [阶段 2](tests/STAGE2.md) 验收记录 |

---

## 关于公平性与隔离评测

- **统一视野与引擎**：手写 BOT 与网络 BOT 接收完全一致的 CRForge `PUBLIC`（`observation.v1`）公开席位观测，每 5 tick 同步决策一次。
- **严格隔离**：手写赛道先在独立、断网、限资源的容器中编译。每席均在独立无特权 Docker 容器中运行（1 CPU、768 MiB 内存、48 进程上限、只读挂载、断网仅回环），启动、单步与累计耗时均受限。
- **可追溯版本**：每次提交绑定 PR 作者、PR 编号、完整 commit SHA 与文件内容哈希；相同输入只产出并保留一份防篡改正式回执。
- **正式评分**：两赛季分别做全图 Bradley–Terry 拟合，以 weak 为 0 分，每十倍胜算对应 400 分。总榜取两科均值，默认展示双科选手。

---

## 部署线上评测与本地验证（维护者）

<details>
<summary>展开查看 GitHub Actions、Pages 与完整测试命令</summary>

### 启用线上评测

1. 保护默认分支 `main`，启用 Actions，将 **Settings → Pages → Build and deployment → Source** 设为 **GitHub Actions**。仓库的 `github-pages` 环境允许从默认分支部署，并为受信任的发布任务配置更新 main 上 LEADERBOARD.md 的权限。
2. 在公开仓库的 Actions 策略中，启用匹配 `.github/workflows/preview.yml` 和 `leaderboard.yml` 的事件规则，允许 `pull_request_target`。缺少这条规则时，GitHub 可能在预检启动前将 Fork PR 运行标为 `startup_failure`。[GitHub 事件安全说明](https://docs.github.com/en/actions/reference/security/securely-using-pull_request_target)
3. 创建 `cr-hosted-runtime-v1` Release 并上传 `bot-image.tar.gz` 和在同一目录运行 `sha256sum bot-image.tar.gz > SHA256SUMS` 生成的 `SHA256SUMS`。从通过验收的机器按 `seasons/s1-preview/bot-image.txt` 锁定的镜像 ID 导出。托管机加载镜像后会检查该 ID，并从锁定版本、补丁和已验证的数据表冷构建 CRForge。C++ 评测还按 `Dockerfile.compiler` 中锁定的 GCC 镜像构建独立编译环境。
4. 创建空的 `cr-benchmark-history-v1` Release 并将其作为评测台账。发布任务为每个有正式结果的 PR 提交新增按阶段命名的 ZIP 资产，每份包含该阶段全部已核验分片。保留这些资产可重建完整门户。同一 PR 和 SHA 重跑会读取并使用已归档的结果。
5. 创建 `benchmark-approved` 标签，在仓库 Actions variables 设置 `CR_BENCH_RUNNER_ENABLED=true`。从 `main` 手动运行一次 **Publish results**，确认 S1 与 S2 页面可访问。
6. 外部 Fork PR 的提交或更新先通过预检。维护者审核当前 SHA 后添加标签，触发 `ubuntu-24.04` 托管机上的评测、归档与发布。更新 PR 后移除标签，再审查新 SHA 并重新添加标签。

首次上线可从 `main` 手动运行 **Benchmark submission**，由托管机执行隔离对局并输出测试站点 artifact。正式投稿由真实 PR 及审批标签触发。用 **Publish results** 可以从 Release 台账重建 Pages。环境故障修复后可重跑相同的批准工作流；如当前 PR head 已更新，审核更新后的提交并重新打标签。

### 线上结果与诊断

公开 Release 只收录用于生成 Pages 的版本记录、正式回执与允许公开的回放。BOT 标准错误、逐步计时与裁判运行日志留在评测进程的本地工作目录。GitHub 托管机在 job 完成后回收该目录。受信任的本地评测可按 [社区运营说明](COMMUNITY.md#公开结果与诊断) 核验投稿人身份后导出席位诊断。

单机调试可信 checkout 可直接运行：

```bash
python -m referee.submission --pr 1 --author alice --base <完整SHA> --head <完整SHA>
```

### 运行测试套件

```bash
python -B -m unittest discover -s tests -v
CR_TEST_DOCKER=1 python -B -m unittest tests.test_compiler tests.test_referee -v
python -B -m tests.pr_trial
python -B -m tests.sandbox_acceptance
```

双赛道的隔离对局、编译故障与门户验收见[阶段 2.5 验收记录](tests/STAGE2_5.md)。

</details>

---

## 许可与致谢

- 本仓库源码采用 [Apache-2.0 许可](LICENSE)；第三方资产与各参赛投稿沿用其各自目录中的 `LICENSE` / `NOTICE` 声明。
- 再次致谢 **[CRForge](https://github.com/voonhous/crforge)** 提供开源、逐帧对齐的《皇室战争》模拟器内核，以及 **[meow-ai-arena](https://github.com/chen-006/meow-ai-arena)** 对社区投稿与 Agent 评测工作流的启发。
- 本项目为非官方的科研与社区基准测试项目，与 Supercell 无关；"Clash Royale" 与 "Supercell" 为 Supercell Oy 的注册商标。
