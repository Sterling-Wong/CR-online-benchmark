# CR Online Benchmark

用 CRForge 对弈、调试皇室战争 BOT，并按投稿版本查看结果。S0 预览提供 20 套卡组、Python SDK、三套手写对手、ONNX 起步模板和 PPO_BASIC_128 网络基线。

GitHub Pages 部署后，结果门户可按 BOT、版本、对手和卡组查询，并打开公开回放。[S0 线上结果](https://sterling-wong.github.io/CR-online-benchmark/) · [S2 线上结果](https://sterling-wong.github.io/CR-online-benchmark/s2-deckbuild/)

## 第一次运行

在 Linux x86-64 或 WSL2 安装 Git、Python 3.12（含 venv）、JDK 21 和 Docker Engine。在工作目录运行以下命令。首次构建需要联网下载 Gradle 依赖和游戏数据，磁盘中已有版本一致的数据表时可直接复用。引擎构建命令、资源来源、指纹与离线选项见 [engine/README.md](engine/README.md)。

```bash
git clone https://github.com/Sterling-Wong/CR-online-benchmark.git
cd CR-online-benchmark
python3.12 -m venv .venv
source .venv/bin/activate
python -m pip install -r engine/requirements.txt
python -m engine.build --assets cdn
docker build --platform linux/amd64 -t cr-benchmark-bot:s0 .
python workspace/play.py
```

最后一条命令默认用 weak 对 mid，打印胜方（0 为 A、1 为 B、null 为平局）、皇冠、结束 tick、镜像 ID 和双方版本。相同输入重跑会读取已有回执。结果页写入 `results/s0-preview/index.html`，逐局数据为同目录下的 `matches.csv` 和 `receipts/`。

## 写一个 BOT

```bash
cp -r workspace/templates/rule submissions/alice__first
python workspace/check.py submissions/alice__first --author alice
python workspace/play.py --bot-a submissions/alice__first --bot-b bots/strong --deck-a p04 --deck-b p04 --seed 42
```

将 alice 换成自己的 GitHub 登录名。在 `bot.py` 的决策函数里读取手牌、实体、事件和合法落点，返回等待、出牌或技能动作。写网络 BOT 可复制 `workspace/templates/onnx`，其中带可运行的微型 ONNX 模型。网络基线的 [CPU ONNX 推理包](https://github.com/Sterling-Wong/CR-online-benchmark/releases/tag/s0-ppo-basic-128-v1) 可独立下载。模型导出、安装及验收见 [PPO_BASIC_128 说明](bots/moonlight_ppo_basic_128/README.md)。

投稿前运行 `python workspace/check.py submissions/alice__first --smoke` 完成一局隔离体检，再按规则提交公开 PR。[规则与包格式](RULES.md) · [进程协议和样例](PROTOCOL.md)

没有 Docker 时，可为自己编写的代码运行 `python workspace/check.py submissions/alice__first --author alice --smoke --local`。选手和 Coding Agent 可从 [Agent 参赛指南](AGENT_PROMPT.md) 起步。卡牌、赛季和运营规则见 [S0 卡牌速查](seasons/s0-preview/CARDS.md)、[S2 自组牌](seasons/s2-deckbuild/README.md) 和 [社区规则](COMMUNITY.md)。

结果页支持按开发方式筛选、查看历史版本以及逐场打开二维回放。打开本地动态回放时，在仓库根运行以下命令，然后访问 `http://127.0.0.1:8000/` 并选择赛季。单独下载的回放也可用 [独立播放器](site/viewer.html) 打开。[回放格式](REPLAY_FORMAT.md)

```bash
python -m referee.records --site results/s0-preview
python -m http.server 8000 --bind 127.0.0.1 --directory results/s0-preview
```

## 部署评测机

1. 在仓库设置中保护默认分支并启用 Actions。使用自动发布工作流时，将 GitHub Pages 的 Source 设为 GitHub Actions。
2. 在专用 Linux 机器安装 Docker、JDK 和裁判 Python 环境，按上面的步骤构建引擎。注册一个带 `cr-benchmark` 标签的 self-hosted runner，配置为一台机器一个 runner。
3. 线上试跑按 `seasons/s0-preview/bot-image.txt` 指定的完整镜像 ID 启动。可在已验证的构建机运行 `docker save cr-benchmark-bot:s0 -o bot-s0.tar`，在评测机运行 `docker load -i bot-s0.tar`，再用 `docker image inspect "$(cat seasons/s0-preview/bot-image.txt)"` 核对。自行构建新赛季镜像时，由维护者验收并把新的镜像 ID 提交到该锁文件。
4. 为 runner 服务设置 `JAVA_HOME`、`CR_BENCH_PYTHON`（裁判 Python 的绝对路径）、`CR_BENCH_RUNTIME`（持久目录）和 `CR_ARENA_CRFORGE_RUNTIME`（已构建引擎的目录）。后三项的目标均应位于 Actions checkout 之外，令服务账号可读引擎、可写运行目录、可调用 Docker。在仓库 Actions variables 设置 `CR_BENCH_RUNNER_ENABLED=true` 后启用自动评测和发布。仅配置 GitHub 托管服务时，PR 仍可运行源码预检。
5. 建立 `benchmark-approved` 标签。打开、更新或重开投稿先在 GitHub 托管机预检。维护者审查当前 commit 后添加该标签，专用 runner 才会启动。投稿更新后，维护者须移除并重新添加标签，以批准新的 head。两处预检都拉取 `refs/pull/<PR号>/head` 并核对事件中的完整 SHA。试跑的对手、预置牌组和种子由 `seasons/s0-preview/trial.json` 指定。
6. 已批准的评测完成后，发布工作流从持久台账分别构建 S0 和 S2 页面，再部署到 Pages。修复评测环境后可重跑已批准版本，手动触发 Publish results 可重新发布现有台账。首次线上验收应由外部账号开 Fork PR，依次核对公开预检、加标签前后的 runner 行为、更新后重新审批，以及 Pages 上对应 commit 的回执和回放。

单机也可以从已取得 base/head Git 对象的可信 checkout 运行 `python -m referee.submission --pr 1 --author alice --base <完整SHA> --head <完整SHA>`。每场以卡组、种子、实现、运行资产、资源限制和双方版本生成 ID，用文件锁协调并发，用原子替换保存正式回执。尝试记录和受限日志在 `$CR_BENCH_RUNTIME/matches/<ID>/attempt-*/`。步骤耗时文件 `decisions.jsonl` 每行依次记录席位、tick、消息字节、视图投影耗时、JSON 编码耗时和应答往返耗时（纳秒）。迁移评测机时备份整个持久目录。可随时运行 `python -m referee.records` 从校验通过的回执重新生成页面。

## 验证

```bash
python -B -m unittest discover -s tests -v
CR_TEST_DOCKER=1 python -B -m unittest tests.test_referee -v
python -B -m tests.pr_trial
python -B -m tests.sandbox_acceptance
```

投稿验收用临时 Git 仓库模拟 Fork PR，验证 S0 手写、S0 ONNX、S2 自组牌三份投稿的 Docker 整局、回执去重和分季发布，并检查 PR 更新后旧 SHA 失效、非法自组牌被拒。结果在 `.runtime/pr-trial/site/`。协议、牌组、分档和模型实验见 [阶段 1 验收](tests/STAGE1.md)。Fork、S2、训练一致性与浏览器交互实测见 [阶段 2 验收](tests/STAGE2.md)。
