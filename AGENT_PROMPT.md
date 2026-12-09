# 让 Coding Agent 编写并体检 BOT

在已克隆的 CR Online Benchmark 仓库中，将下方文本交给 Coding Agent。将 `alice` 换成你的 GitHub 登录名，并为本次作品选择目录标识。

## 任务提示词

在当前仓库实现一个可以提交 S0 试跑的 BOT。我的 GitHub 登录名是 `alice`，作品标识是 `first`。先读完这些文件，再修改作品代码。

- 用 [README](README.md) 准备 Python 3.12 环境、锁定版 CRForge 和选手镜像。
- 按 [RULES.md](RULES.md) 核对推理预算、文件允许范围和 `meta.json`。
- 用 [PROTOCOL.md](PROTOCOL.md) 的真实 `observe` 样例确认字段类型、席位方向与落点位序。卡牌 ID 和费用查 [S0 卡牌速查](seasons/s0-preview/CARDS.md)。
- 先读 [手写模板](workspace/templates/rule/bot.py) 与 [Python SDK](workspace/sdk/cr_benchmark/__init__.py)。有现成 ONNX 模型时可用 [ONNX 模板](workspace/templates/onnx/README.md)。

只在 `submissions/alice__first/` 内改动作品文件。先复制模板并替换 `meta.json` 的示例值，再实现策略。给出一条能用实际公开信息验证的决策规则，例如优先防守靠近己方公主塔的敌方单位。调试日志放在 stderr。用 `legal_cells(observation, slot)` 或 `is_legal_cell(observation, slot, col, row)` 验证落点。技能使用本席观测中对应实体的 `ability_id`。没有合适动作时返回 `wait()`。

```bash
cp -r workspace/templates/rule submissions/alice__first
# 编辑 submissions/alice__first/bot.py 和 meta.json 后执行
python workspace/check.py submissions/alice__first --author alice
python workspace/check.py submissions/alice__first --author alice --smoke
python workspace/play.py --bot-a submissions/alice__first --bot-b bots/mid --deck-a p04 --deck-b p04 --seed 42
```

机器只有 CRForge 本地环境时，可用 `python workspace/check.py submissions/alice__first --author alice --smoke --local` 执行你自己编写的 BOT。记录体检实际运行方式。Docker 体检与线上评测使用锁定的 BOT 依赖。

确认体检返回 `completed`，记录场次 ID，检查另一席方向的落点，并确认 Git 改动只涉及当前投稿。交付能直接提交的目录，说明策略、资料来源、执行命令与实测结果。报告仍缺少的运行环境或验收证据。将公开 PR 发起留给投稿者。

要参加 S2 自组牌试跑，按 [S2 规则](seasons/s2-deckbuild/README.md) 在同一投稿目录增加 `deck.json`。体检会自动使用这套自组牌。

## 训练侧调试

训练侧可用 [PublicEnv](workspace/training.py) 读取与参赛 BOT 相同的公开协议观测。在 `with PublicEnv() as env` 中调用 `env.reset(deck_a, deck_b, seed)`，获得两席的初始观测。每次 `env.step(action_a, action_b)` 返回新的观测对和 `None`，到终局时返回 `None` 和公开结果。批量自对弈时按待测牌组和种子重复调用 `reset`。模型发布沿用 ONNX 模板和 `--smoke` 入口。

核对训练接入时，为双方固定同一份种子、牌组和动作序列，逐步比对两席协议观测及终局。固定指令和公开视野回归可用以下命令复验。

```bash
python -B -m unittest tests.test_training tests.test_engine_crforge tests.test_protocol -v
```
