# 正式赛制

S1 和 S2 各设手写 C++（`code`）和 ONNX 模型（`model`）两条赛道。双方在同一 tick 各自读取公开观测，裁判收齐动作后统一推进 CRForge。两赛道共用 [cr-benchmark.v1 协议](PROTOCOL.md)，以共用锚点定标，并支持按赛道筛选。

S1 使用平台发牌。默认对局使用 p01 对 p02，种子为 1，手动试跑可选择 p01 至 p24。当前使用排位开局、16 级配置，每 5 tick 决策一次，最多运行 12,000 tick。牌组详见 [decks.json](../../seasons/s1-preview/decks.json)。S1 资格赛抽取四轮非镜像及一轮镜像，144 局。合并后补跑 456 局。S2 决斗赛资格赛 120 局，合并后补跑 180 局。总榜对两项正式 BT 分各取 50%。

## 评测预算

| 项目 | 手写 C++ | ONNX 模型 |
| --- | --- | --- |
| 软件 | GCC C++20、`-O2`、官方 C++ SDK | Python 3.12、NumPy、ONNX Runtime CPU、Python SDK |
| 构建 | 独立隔离编译，最长 30 秒 | 镜像提供固定依赖，直接加载提交的 ONNX |
| 启动握手、每步应答 | 15 秒、200 毫秒 | 30 秒、2 秒 |
| 每席 CPU、内存、进程 | 1 CPU、192 MiB、16 个进程或线程 | 1 CPU、768 MiB、48 个进程或线程 |
| 每席累计应答等待、整场墙钟时限 | 40 秒、600 秒 | 75 秒、600 秒 |
| 标准输出、标准错误 | 每条应答 8 KiB、每席整局日志 64 KiB | 每条应答 8 KiB、每席整局日志 64 KiB |

单步超时视作等待，单局同一席累计第 15 次以 timeout_limit 判负。回执记录超时次数、P50、P95 和最大耗时。

整场计时包含引擎和两席启动。编译容器断网，源码和 SDK 只读，每次编译可用 1 CPU、512 MiB 内存、32 个进程以及 64 MiB 临时空间。各席运行在独立的无特权容器中，镜像与输入只读，临时目录为 16 MiB，网络命名空间只含回环接口。编译故障和运行故障分别写入回执，编译日志可在可信本地运行目录查看。

线上批准版本由 GitHub 托管机评测。Release 保存终态版本、回执和获准公开的回放，临时机器释放时清理私有运行文件。环境故障可重试。调试自己编写的代码可用 `--local`，使用宿主 GCC 或 Python，回执记录其运行方式。

## 公开投稿

每个 PR 只改 `submissions/<s1或s2>/<GitHub登录名>__<作品标识>/` 下的一份作品。手写赛道用 [C++ 模板](../../workspace/cpp/template.cpp) 和 [官方 C++ 基线元数据](../../submissions/_example/s1/code/meta.json) 起步，模型赛道沿用 [ONNX 模板](../../workspace/templates/onnx)。

| `meta.json` 字段 | 用途 |
| --- | --- |
| track | 必填，取 `code` 或 `model` |
| name | 公开展示的作品名 |
| entrypoint | `code` 固定为 `bot.cpp`，`model` 填投稿目录内 Python 入口的相对路径 |
| written_by | human、ai 或 human+ai |
| model、tool、based_on | 所用模型、开发工具、参考作品，无相应项填 null；AI 参与时填写模型名 |
| description | 一句话介绍策略 |
| method | 开发方式，如 handwritten、search 或 network |
| code_source、license | 源码和第三方代码的来源、许可 |
| weights_source | `code` 填 `null`，`model` 说明权重或数值资产的来源、版本和许可 |

手写包最多 32 个文件，共 1 MiB。可用 `bot.cpp`、`.h`、`.hpp`、`.txt`、`.md`、`LICENSE`、`NOTICE`、`meta.json` 及 S2 的 `deck.json` 或 `decks.json`。使用官方 SDK 头文件、标准库和本包相对路径的头文件。禁用模型权重。

模型包最多 256 个文件，共 100 MiB。可用 `.py`、`.json`、`.txt`、`.md`、`.onnx`、`.pt`、`.npy`、`.npz`、`LICENSE` 和 `NOTICE`，至少提供一个完整的 ONNX 模型。投稿不能带 Git LFS 指针、依赖安装清单或自定义镜像。路径使用 ASCII 字母、数字、下划线、点和连字符，细节见 [预检实现](../../referee/packages.py)。

公开版本绑定 PR 作者、PR 编号、完整 Git commit 和逐文件内容摘要。更新 PR 会生成新的出战版本。GitHub 检查提供排队与预检状态，评测结束后可在相应赛道按 commit 查找版本和场次回执。未标注赛道的记录可在「历史与未分类」查询。

## S2 自组牌与社区运营

在包根目录添加 `deck.json` 或 `decks.json` 可参加 S2 决斗赛。S2 沿用相同协议及各赛道预算。选牌、校验和回执字段见 [S2 组牌说明](../../seasons/s2-deckbuild/README.md)。普通作者在 S2 的每条赛道限一份作品，更新原目录即可替换参赛版本。可附 64 KiB 以内的 UTF-8 NOTES.md。作品来源声明、重复投稿、撤榜、复测与申诉流程见 [社区运营规则](COMMUNITY.md)。

## 赛季决赛

S2 每月从正式榜冻结前 12 份作品，每对五套错排换边打 10 局，共 660 局。S1 可在赛季末手动启动前 8 名循环赛，每对使用 144 局标准对称题库。人数足够时，Season finals 工作流生成独立的互克矩阵与精选回放，可从该次运行的 `finals-matrix-and-replays` 下载。
