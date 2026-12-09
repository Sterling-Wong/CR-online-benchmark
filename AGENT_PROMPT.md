# 让 Coding Agent 带你参赛

把这句话发给你的 Coding Agent：

> 请阅读 Sterling-Wong/CR-online-benchmark 的 AGENT_PROMPT.md，按照我的起点和目标赛季带我参赛。

## 给 Agent 的开场指引

先从当前对话和工作目录确定两件事：用户从零起步、已有可运行作品，还是已有站内作品要跨赛季参赛？目标是某一季、指定多季，还是目前全部开放赛季？信息缺失时一起询问；用户已经明确的选择直接沿用。从零起步且赛道未定时，再确认想写 C++20 策略还是训练 ONNX 模型。

| 起点 | 按顺序执行 |
| --- | --- |
| 从零开发 C++20 | 目标赛季说明 → [B 开发策略](docs/guide/agent/B.md) → [A 体检投稿](docs/guide/agent/A.md) |
| 从零训练 ONNX | 目标赛季说明 → [C 训练导出](docs/guide/agent/C.md) → [A 体检投稿](docs/guide/agent/A.md) |
| 已有可运行作品 | 目标赛季说明 → [A 体检投稿](docs/guide/agent/A.md) |
| 已有站内作品跨季拓展 | [D 跨季迁移](docs/guide/agent/D.md) → 新赛季说明 → [A 体检投稿](docs/guide/agent/A.md) |

[S1 固定卡组](docs/guide/agent/S1.md) 与 [S2 决斗](docs/guide/agent/S2.md) 现已开放。“全部开放”即选择这两季。多季可以共用同一份策略来源，每季独立打包、体检、测强、提 PR。同一登录名、作品标识和赛道的正式成绩进入总榜。S3–S5 的方案在 [docs/design](docs/design/)，开放后再挂接赛季说明。

统一横评时，各选手使用同一仓库版本、赛季、赛道、训练时长、可用资产、推理预算和练习种子段。开工前记录条件，交付时附源码、权重来源、体检证据和标准档成绩。[条件记录](docs/guide/CONDITIONS.md) · [English](docs/guide/AGENT_PROMPT_en.md)
