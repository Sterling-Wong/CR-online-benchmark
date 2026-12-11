# C · 训练与导出 ONNX 模型

> 适用场景：从零训练 `model`（Python + ONNX Runtime CPU）赛道 BOT。开发前请先读完入口的「皇室战争速查」与 `workspace/templates/onnx/train_example.py`。

## 第 1 步：检查训练环境并建包

在仓库根目录执行（参加 S2 时把 `s1` 换成 `s2`）：

```bash
python workspace/doctor.py --training
python workspace/scaffold.py s1 model alice__model
```

首次安装训练依赖（`requirements-bot.lock` 与 `onnx==1.18.0`）见 [ONNX 模板安装与训练说明](../../../workspace/templates/onnx/README.md)。若采用标准限时评测，环境通过后运行 `python workspace/timer.py start submissions/s1/alice__model --track model`（默认 `480` 分钟，可用 `--budget <分钟>` 调整）启动计时。

## 第 2 步：跑通最小端到端训练示例

用一条命令验证“并行采样 → 拟合 → 导出 CPU ONNX → 数值一致性核对”整条链路（输出目录须是新目录）：

```bash
python workspace/templates/onnx/train_example.py --workers 2 --output submissions/s1/alice__trained
```

将自己训练出的权重放入正式投稿包时，务必同步更新入口脚本 `bot.py`、权重来源说明 `weights_source` 与训练条件记录（数据、随机种子、步数、算力）。

参加 S2 时，第 1 步用 `python workspace/scaffold.py s2 model alice__model` 建正式包。上面的训练示例固定使用 S1 的 `p01/p02` 采样，将 `--output` 指向尚不存在的临时目录（如 `.runtime/onnx-s2-example`）。导出后把 `bot.py` 和 `policy.onnx` 复制进正式包，保留 `deck.json`，或按 [S2 组牌规则](../../../seasons/s2-deckbuild/README.md) 换成 `decks.json`。按实际训练更新正式包 `meta.json` 的 `code_source`、`weights_source`、`based_on` 和署名，再运行 `python workspace/check.py submissions/s2/alice__model --author alice` 预检。

## 第 3 步：设计完整特征与训练循环

- **读懂完整局面字段**：`train_example.py` 只演示了读取 4 张手牌费用。构造完整局面特征（塔血、`towers[].tower_troop_id`、场上单位、圣水、`evolution_runtime_states`、`ability_sources`、合法落点位图与手牌 `form_code`：`0` 普通 / `1` 觉醒 / `2` 英雄）前，请先查阅 [完整 `observe` 样例](../PROTOCOL.md#完整-observe-样例)。
- **并行采样环境**：单局调试用 `PublicEnv(fast=True)`，多进程批量采样用 `VectorPublicEnv(workers)`（见 [workspace/training.py](../../../workspace/training.py)）。每席只编码自己的公开观测，不泄露对手私有状态。
- **S2 自组卡组采样**：`PublicEnv.reset(deck_a, deck_b, seed)` 与 `VectorPublicEnv.reset([(deck_a, deck_b, seed), ...])` 除接受 S1 预设名（`"p01"`–`"p24"`）外，也直接接受 `referee.deckbuild` 解析出的 S2 阵容字典：

```python
from pathlib import Path
from referee.deckbuild import submitted_deck, submitted_lineup
from workspace.training import PublicEnv

deck = submitted_deck(Path("submissions/s2/alice__model/deck.json").read_bytes())
# 五套阵容用：decks = submitted_lineup({"decks.json": Path("submissions/s2/alice__model/decks.json").read_bytes()})["decks"]
with PublicEnv(fast=True) as env:
    obs_a, obs_b = env.reset(deck, "p02", seed=1)
```

- **S2 多卡组路由技巧**：S2 提交 5 套阵容时，可在同目录下按己方 8 张基础卡 ID 升序命名专用权重（`deck-<id1>-...-<id8>.onnx`），由 `bot.py` 自动路由。

## 第 4 步：牢记 CPU 推理预算与超时容错

| 资源 / 时限 | ONNX 模型赛道上限 | 说明 |
| --- | --- | --- |
| 容器配额 | `1 CPU` / `768 MiB 内存` / `48 进程或线程` | 断网、只读挂载，镜像提供固定依赖 |
| 启动握手 | `30 秒` | 在 `start()` 内加载 `.onnx`，设单线程推理 |
| 单步决策 | `2 秒` | 建议控制在中位 `< 50 ms`，避免整局超时 |
| 整局累计思考 | `75 秒` | 超出即判 `seat_time_limit` 负 |
| 超时容错 | **前 14 次单步超时降级为 `wait()`** | 单局同一席累计**第 15 次**超时判 `timeout_limit` 负 |

## 第 5 步：复盘并进入提交流程

按入口的 [本地命令速查](../../../AGENT_PROMPT.md#五本地命令速查) 完成单局对战、4 局体检与 `challenge.py` 测强，用 `inspect_replay.py` 复盘负局；若处于标准限时模式，定期用 `python workspace/timer.py check` 查看余时并在收尾执行 `finish`。确认达标后衔接 [A · 打包、体检与投稿](A.md) 提交作品、训练条件与 `summary.md`。
