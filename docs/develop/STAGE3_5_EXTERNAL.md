# 阶段 3.5 独立试水 BOT 实战

S1 的 24 套预设共跑了 144 局对称对局。以 Right lane Agent QA 为固定对手，弱、中、强的胜率为 64.58% → 87.50% → 95.83%，符合严格递增目标。平局计半分后的得分率为 65.625% → 87.500% → 95.833%。每套牌使用一个种子，因此逐套战绩用于定位分歧。

## 对手与赛程

- **独立对手**为阶段 3 Coding Agent 验收留下的 `agentqa__rightlane`。由 Codex 生成，复用公开的 C++ 起步模板，每次取首个合法手牌，以自己的视角沿右路部署。它没有模型权重，独立于本轮三档策略和 PPO，采用 Apache-2.0 许可。保留当时的 `bot.cpp` 和投稿描述。
- **对称赛程**读取 [S1 24 套预设](../../seasons/s1-preview/decks.json)。每一档分别对阵同一对手，双方用同套牌，固定种子后互换底部和顶部席位。预设 `pNN` 的对局种子为 `47401 + NN`（47402–47425），三档共用此套种子。
- **运行环境**在锁定的 GCC 14 编译容器构建，使用项目 CRForge 裁判及本地持久标准输入/输出进程。最多并行两局，卡和王塔均为 16 级，每 5 tick 决策，最多 12,000 tick。C++ 座席使用 200 ms 单步及 40 秒累计决策限额。
- **指标**胜率计整局胜利。得分率给平局半分。P95 汇集该档所有实际决策样本，按裁判的分位算法计算。`最高单局 P95` 是 48 个对局各自 P95 的最大值。

## 三档结果

| 官方档位 | 胜–平–负 | 胜率 | 得分率 | 故障局 | 超时（官方 / 对手） | 决策数／席 | P95 ms（官方 / 对手） | 最高单局 P95 ms（官方 / 对手） |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| `weak` | 31–1–16 | 64.58% | 65.625% | 0 | 0 / 0 | 37,603 | 2.466 / 2.115 | 9.513 / 8.362 |
| `mid` | 42–0–6 | 87.50% | 87.500% | 0 | 0 / 0 | 32,756 | 4.954 / 4.736 | 12.552 / 10.849 |
| `strong` | 46–0–2 | 95.83% | 95.833% | 0 | 0 / 0 | 28,199 | 0.793 / 0.519 | 6.698 / 6.538 |

## 各套牌战绩

每格均为官方档位的胜–平–负。每套牌两局。

| S1 预设 | weak | mid | strong |
| --- | ---: | ---: | ---: |
| `p01` | 2–0–0 | 2–0–0 | 2–0–0 |
| `p02` | 1–0–1 | 2–0–0 | 2–0–0 |
| `p03` | 1–0–1 | 2–0–0 | 2–0–0 |
| `p04` | 2–0–0 | 2–0–0 | 2–0–0 |
| `p05` | 2–0–0 | 2–0–0 | 2–0–0 |
| `p06` | 2–0–0 | 2–0–0 | 2–0–0 |
| `p07` | 2–0–0 | 1–0–1 | 2–0–0 |
| `p08` | 2–0–0 | 2–0–0 | 2–0–0 |
| `p09` | 2–0–0 | 2–0–0 | 2–0–0 |
| `p10` | 2–0–0 | 1–0–1 | 2–0–0 |
| `p11` | 1–0–1 | 2–0–0 | 2–0–0 |
| `p12` | 0–0–2 | 1–0–1 | 2–0–0 |
| `p13` | 0–0–2 | 1–0–1 | 1–0–1 |
| `p14` | 1–1–0 | 2–0–0 | 2–0–0 |
| `p15` | 1–0–1 | 2–0–0 | 2–0–0 |
| `p16` | 2–0–0 | 2–0–0 | 2–0–0 |
| `p17` | 0–0–2 | 2–0–0 | 2–0–0 |
| `p18` | 0–0–2 | 1–0–1 | 2–0–0 |
| `p19` | 1–0–1 | 2–0–0 | 2–0–0 |
| `p20` | 2–0–0 | 1–0–1 | 2–0–0 |
| `p21` | 2–0–0 | 2–0–0 | 2–0–0 |
| `p22` | 0–0–2 | 2–0–0 | 2–0–0 |
| `p23` | 1–0–1 | 2–0–0 | 1–0–1 |
| `p24` | 2–0–0 | 2–0–0 | 2–0–0 |
| 得分率 ≥ 50% 的预设 | 19/24 | 24/24 | 24/24 |

## 实测输入与证据摘要

- CRForge 卡表版本 `16.635.8`，源码提交 `81c05ce30c02180c3a03234ce6f77a3ea40e15cd`，卡表 SHA-256 `0f79187ab5234d194abfbc352110152e67ea7a895020b4040581db9b7f224459`。
- 编译容器镜像 ID `sha256:0634042c26f0fb00c97748cb772482eff4af3597f04a5502095f1a3628f777b8`。
- `cards.hpp` 的 SHA-256 为 `72c8c9a9e6442cdf266fc06c5a0ccb43e6030fdc865574acafd5fe777225a195`。
- `cr_arena.hpp` 的 SHA-256 为 `4233baf2333629e592addcd620b7caa07a23a11155acf39e76ef23e275314443`。
- `cr_main.cpp` 的 SHA-256 为 `40a0c2f6a84732ce6082709b44cf384566bcaea9f1c0920c78b8a2e8883db764`。
- 强档的 `forecast.hpp` SHA-256 为 `b2ce9fe8c23bd8bef7e059740f184a2e5a05b1c8587fc54ed8865705a1593261`。

| BOT | 投稿包摘要 | `bot.cpp` SHA-256 | 可执行文件 SHA-256 |
| --- | --- | --- | --- |
| `weak` | `8cef8459fdbd6978be9c9a29c25e57375dfd9e010fadf20fe665d1b1c0b6da8e` | `14e52ad4212cfbc759939313bb4e58f3d6b61be2fd12332b67b2c8e771c739c6` | `bb244c61f00c2d13d171dba36f4b3d016773f56227064f2f09f70dfa2da07e8d` |
| `mid` | `ef3f90eb9c22e5556297957bab063f8ae5b5fb1ebbe3131c90cfd113792f715c` | `ac39020963af59b9a495b24e70ed36f9871cdd96cd9cdf221378503512edf260` | `86c2e21ab8c9a37486a247843f18859e8b45b7bf0cc75b6c986ce719fa5929eb` |
| `strong` | `8fb1f4fe5f393827f00960e0a5352f1df3780f712acfcaf9f63bcb1b60213754` | `029470b8026641b02b84300d6777725bff7c78a7ded4f79700be860c124da21a` | `12d9f3115728f19c28fb75a07f6002e60cdd9ad828f7d86cf49c034dc7a7a41b` |
| `rightlane` | `3097057ce221aad17d03b8a3c60b372ddc9c39edc5f6d29978c0e3a97a094c53` | `75e5911a705e3dd7a0cd07af409f635e250732bce3074850110ca19d71a4c767` | `80ad8a82eaee32feb2875d8df262d690c0ed93472b5095bdddcb82b60809b62e` |

每档的 48 条裁判回执均含座席、种子、牌组、引擎版本和用时。按字典序排列回执的 SHA-256 字符串，将数组序列化为紧凑 JSON，再计算 SHA-256 得到下表。

| 档位 | 回执集 SHA-256 |
| --- | --- |
| `weak` | `98f5bc545c596111296142f8bbbe2028413267823596e44e5d8f34d279cbec26` |
| `mid` | `2053b2b1b0cd3c380c45c9176013b7ba1fbfe37fcb72744812d62c32b7914b52` |
| `strong` | `cd7ae0b154a5fd189f9573ed35756e74a4dba643aee6f9a73f6035ae3cef2612` |

## 试水对手源文件

原始 `bot.cpp` 如下。复制代码块并保留末尾换行可复核上表的源码摘要。

```cpp
#include "cr_arena.hpp"

#include <algorithm>
#include <cstdlib>

void init(int /*seat*/) {
    // Reset match-specific state here.
}

cr::Action decide(const cr::Observation& obs) {
    const int front_row = obs.owner == 0 ? 12 : cr::rows - 1 - 12;
    const int front_col = obs.owner == 0 ? 13 : cr::columns - 1 - 13;
    const auto distance = [front_row, front_col](cr::Cell cell) {
        return std::abs(cell[0] - front_col) + std::abs(cell[1] - front_row);
    };

    for (int slot = 0; slot < cr::hand_size; ++slot) {
        const auto cells = obs.legal_cells(slot);
        const auto target = std::min_element(cells.begin(), cells.end(), [&distance](cr::Cell a, cr::Cell b) {
            return distance(a) < distance(b);
        });
        if (target != cells.end()) {
            return cr::play(slot, (*target)[0], (*target)[1]);
        }
    }
    return cr::wait();
}
```

原始 `meta.json` 用于复核投稿包摘要。

```json
{
  "name": "Right lane Agent QA",
  "entrypoint": "bot.cpp",
  "method": "handwritten",
  "code_source": "CR Online Benchmark C++ template",
  "weights_source": null,
  "license": "Apache-2.0",
  "track": "code",
  "written_by": "ai",
  "model": "gpt-6.2-sol",
  "tool": "Codex",
  "based_on": "workspace/cpp/template.cpp",
  "description": "Plays the first legal hand slot along the right lane from either seat."
}
```
