# Moonlight PPO Basic 128

PPO Basic 128 随 S0 发布，现为模型赛道的官方参考 BOT，对应 MoonlightCR 的 `PPO_BASIC_128.pt`。输入张量沿用 `moonlightcr-full-fair-v3`，参赛入口收到与手写 BOT 相同的精简 `observation.v1`。运行依赖 Python 3.12、NumPy 2.2.6、ONNX Runtime 1.22.1 CPU 和参赛 SDK。

源权重及输入合同的 SHA-256 见 [model_lock.json](model_lock.json)。正式入口只接受该权重导出的运行包。

## 使用发布包

从 [S0 模型发布页](https://github.com/Sterling-Wong/CR-online-benchmark/releases/tag/s0-ppo-basic-128-v1) 下载 ONNX 包和 `SHA256SUMS`。在仓库根目录执行以下命令即可下载并校验 ONNX 包。

```bash
base=https://github.com/Sterling-Wong/CR-online-benchmark/releases/download/s0-ppo-basic-128-v1
bundle=moonlight-ppo-basic-128-onnx-cpu.tar.gz
mkdir -p .runtime/downloads
curl -fL "$base/$bundle" -o ".runtime/downloads/$bundle" &&
echo "f8614087df5dfbfe8337e7b64ba31da371333fcaaf81909321e4959bd86cfe95  .runtime/downloads/$bundle" | sha256sum -c - &&
tar -xzf ".runtime/downloads/$bundle" -C bots/moonlight_ppo_basic_128
```

配套 Git 标签为 `s0-ppo-basic-128-v1`。项目 checkout 提供 `assets/` 中的静态资源。

| 文件 | 用途 |
| --- | --- |
| `model/manifest.json` | 源权重、输入合同、导出器和运行时及静态资源的字节数与 SHA-256 |
| `model/heads.onnx` | 公开特征到动作类型、手牌、牌面记忆和下一步 LSTM h/c |
| `model/tiles.onnx` | 给定手牌与牌面记忆的落点 logits |
| `assets/vocab.json` | 训练时的原始 ID 行序，0 为填充，1 为未知 |
| `assets/features.npz` | 卡牌和效果静态矩阵的可审核副本，模型图内也包含这些特征 |
| `assets/card_costs.json` | 估计对手已公开卡牌和缺少有效费字段时使用的基础费用 |

入口在启动时核对运行包及随 checkout 提供的静态资源摘要。静态资源可独立体检。

```bash
python bots/moonlight_ppo_basic_128/static_resources.py
```

词表的 1,666 个 ID 来自 PPO Basic 128 的冻结权重头。使用该词表和 MoonlightCR 的版本化游戏资源编译器，重新生成了 1,668 × 28 的卡牌矩阵和 1,668 × 27 的效果矩阵，含填充和未知 ID 各一行。两份矩阵都通过源权重输入合同的摘要校验。费用表来自 MoonlightCR 跟踪的 `source/common/model-assets/card_costs.json`。

安装后从仓库根目录运行一局。

```bash
python workspace/play.py --bot-a bots/moonlight_ppo_basic_128 --bot-b bots/weak
```

## 从受信任的源权重导出

维护环境使用 PyTorch 2.8.0 CPU、ONNX 1.18.0 和上述推理依赖。准备支持该输入版本且恢复了冻结静态资源的 MoonlightCR 工作区，按其资产清单恢复 `16.635.8-062a11e0` 模型资源。以下命令从 Benchmark 仓库根目录运行。

```bash
export PYTHONPATH="$PWD:$PWD/workspace/sdk"
python bots/moonlight_ppo_basic_128/export.py \
  --moonlight /path/to/MoonlightCR \
  --checkpoint /path/to/PPO_BASIC_128.pt \
  --output bots/moonlight_ppo_basic_128/model
mkdir -p .runtime/ppo-basic-128
tar --sort=name --mtime=@0 --owner=0 --group=0 --numeric-owner \
  -C bots/moonlight_ppo_basic_128 -cf - model | gzip -n \
  > .runtime/ppo-basic-128/moonlight-ppo-basic-128-onnx-cpu.tar.gz
sha256sum .runtime/ppo-basic-128/moonlight-ppo-basic-128-onnx-cpu.tar.gz /path/to/PPO_BASIC_128.pt
```

原始 `PPO_BASIC_128.pt` 由维护者本地保留，用于追溯与等价性验证。公开发布包提供 ONNX 导出产物。独立评测项目只在维护导出和 Full Fair V3 对照时使用 MoonlightCR 工作区。导出器通过 MoonlightCR 严格验证权重输入绑定，并将运行产物写入全新的目录。

## 公开观测映射

- 实体按存活塔、可见实体、稳定公开 ID 排序，最多保留 128 个。坐标转换到各席自己的模型方向，速度由相同实体的连续观测估算。生命值、部署时间、可见的投射物目标和己方技能关联进入对象特征。攻击/移动计时、效果、护盾上限和国王激活等未给出的量使用零值。
- 手牌保留实际槽位。用公开费用、卡牌形态和进化状态补充卡牌特征。循环队列写入下一张预览，其余位置使用未知 ID。
- 公开事件按序更新对方已展示牌和每种牌距上次出现的出牌次数。输入不包含对手未揭示的牌和未展示的在途动作。对手精确圣水、下一次圣水变化时间、塔兵内部计时等不可用数值以零填充。
- 公开技能窗口映射到两个模型控制器，己方排队的出牌和技能按实际执行 tick 写入。落点结果只取可出手牌的公开位图。第 1 席的位图和落点与世界坐标互相旋转 180 度。
- 前 90 tick 更新公开观测历史并等待。此后的隐藏状态随决策递推。动作种类、手牌和落点按冻结的席位与 tick 随机流采样。裁判收到的每个决定仍由同一版公开动作窗口校验。

## 验收命令

准备 CRForge 运行时和仓库 README 中的 C++ 编译与 BOT 运行镜像后，在固定轨迹上给 PyTorch 与 ORT 输入相同张量及零初态。校验动作种类、手牌、落点、合法掩码与递归 h/c。在两套观察路径对照时使用同一 ORT 权重及裁判公开动作窗口。Full Fair V3 路径所用的 MoonlightCR checkout 需要包含当前 CRForge PUBLIC 和 FULL_ENCODER 桥接实现。

```bash
python bots/moonlight_ppo_basic_128/verify.py \
  --moonlight /path/to/MoonlightCR --checkpoint /path/to/PPO_BASIC_128.pt \
  --model bots/moonlight_ppo_basic_128/model --output .runtime/ppo-basic-128-equivalence.json \
  --decks p01 p02 --ticks 600 --require-ability

python bots/moonlight_ppo_basic_128/compare_views.py \
  --moonlight /path/to/MoonlightCR --model bots/moonlight_ppo_basic_128/model \
  --output .runtime/ppo-basic-128-views.json --decks p01 p02
```

可信本地训练环境可加 `--local`，通过宿主 GCC C++20 和静态标准库编译并运行官方基准。

双观测报告保留固定输入逐决策结果、首个分歧、公开特征缺口以及弱、中、强陪练的成局与耗时。用 `--fixed-only` 可仅跑同局面对照。用 `--seat 1` 复跑换边。

## 验收记录

验证使用锁定的 PPO Basic 128 源权重，SHA-256 为 `8c70ea90e5a70f369515db5b59d6d39fba518d53837dccfa9cf2650819e86e7c`。导出模型为 93.3 MiB。

- 固定 CRForge `p01/p02`、种子 `20261129`、第 0 席。120 个公开决策边界覆盖开局、97 步带实体和 17 步可用技能窗。PyTorch 与 ORT 的 138 组落点掩码及 120 步解码均一致。
- 逐元素判定使用绝对与相对误差各 `2e-4`。动作种类、手牌、落点、h、c 的最大绝对误差分别约为 `1.29e-5`、`4.43e-5`、`2.38e-3`、`5.51e-5`、`1.34e-4`，均满足该阈值。ORT 决策 p50 为 20.1 ms，p95 为 34.6 ms。
- 固定局面对照到 tick 600 时，PUBLIC 与 Full Fair V3 均等待，共 102 步。使用 `--fixed-only --fixed-ticks 1800` 延长固定轨迹后，两路有 320 / 342 步动作一致，PUBLIC 出牌 19 次，Full Fair V3 出牌 9 次。首差在 tick 685，PUBLIC 将第 3 槽出到 `[3, 14]`，Full Fair V3 等待。

- 同一牌组和种子的六场陪练全部获得有效终局。每档每条路径一场，均由 Basic PPO128 获胜。

| 陪练 | PUBLIC 终局 tick / 决策 p50 | Full Fair V3 终局 tick / 决策 p50 |
| --- | ---: | ---: |
| 弱 | 1888 / 21.2 ms | 1501 / 22.9 ms |
| 中 | 3291 / 20.7 ms | 3192 / 21.6 ms |
| 强 | 2436 / 20.4 ms | 2081 / 21.2 ms |

正式 ONNX 包经项目 Docker CPU 镜像和公开协议对阵弱档，以 3 比 1 在 tick 1888 取得有效终局。裁判记录 378 步应答，平均往返 23.7 ms，最大 77.0 ms。回执摘要为 `e603682a37d07484f98843682e6aba9b381273d933b8b12def362b396b6199cd`。

发布压缩包 `moonlight-ppo-basic-128-onnx-cpu.tar.gz` 的 SHA-256 为 `f8614087df5dfbfe8337e7b64ba31da371333fcaaf81909321e4959bd86cfe95`。

导出和推理 API 参考 PyTorch 与 ONNX Runtime 官方文档。

[PyTorch ONNX](https://docs.pytorch.org/docs/2.8/onnx.html) · [ONNX Runtime Python API](https://onnxruntime.ai/docs/api/python/api_summary.html)
