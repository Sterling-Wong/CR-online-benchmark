# S0 试跑规则

每席运行一个 Python 3.12 常驻进程。双方在同一 tick 各自读取公开观测，裁判收齐动作后统一推进 CRForge。手写规则、搜索和 ONNX 网络共用同一接口。落点位序、技能目标和错误码见 [PROTOCOL.md](PROTOCOL.md)。

卡组由试跑配置提供。默认对局使用 p01 对 p02，种子为 1，手动试跑可选择 p01 至 p20。当前使用排位开局、16 级配置，每 5 tick 决策一次，最多运行 12,000 tick。完整牌组和设置保存在 [decks.json](seasons/s0-preview/decks.json)。正式赛程、评分和判罚待定。

## 推理预算

| 项目 | 每席预览值 |
| --- | --- |
| CPU、内存、进程 | 1 CPU、768 MiB、48 个进程或线程 |
| 启动握手、每步应答 | 30 秒、2 秒 |
| 每席累计应答等待、整场墙钟时限 | 240 秒、600 秒，包含引擎与两席启动 |
| 标准输出、标准错误 | 每条应答 8 KiB，每席整局日志 64 KiB |
| 文件和网络 | 投稿目录和镜像只读，临时目录 16 MiB，独立网络命名空间只含回环接口 |
| 软件 | 锁定版本的 Python、NumPy、ONNX Runtime CPU 和 SDK |

每席独占一份投稿文件快照。裁判按镜像内容 ID 启动无特权容器。线上每次批准的版本在 GitHub 托管机上评测。Release 保存终态版本、回执和获准公开的回放。环境故障可重试。私有运行文件随临时机器释放。调试自己编写的代码可用 `--local`，这种模式使用宿主 Python，回执记录其运行方式。

## 公开投稿

在 `submissions/<GitHub登录名>__<作品标识>/` 提交一次 PR。该 PR 的全部改动须属于同一份投稿。沿用 [规则模板](workspace/templates/rule) 或 [ONNX 模板](workspace/templates/onnx)，在 `meta.json` 填写以下字段。

| 字段 | 用途 |
| --- | --- |
| name | 公开展示的作品名 |
| entrypoint | 相对于投稿目录的 Python 源文件 |
| method | 开发方式，如 handwritten、search 或 network |
| code_source、license | 源码和第三方代码的来源、许可 |
| weights_source | 使用的权重来源、版本、许可；纯手写填写 null |

允许 Python、JSON、TXT、Markdown、ONNX、PT、NPY、NPZ、LICENSE 和 NOTICE，最多 256 个文件，共 100 MiB。路径使用 ASCII 字母、数字、下划线、点和连字符，详情见 [预检实现](referee/packages.py)。权重作为完整文件随投稿提供。选手代码直接使用镜像内的依赖。投稿不会触发依赖安装或自定义镜像构建。

公开版本绑定 PR 作者、PR 编号、完整 Git commit 和逐文件内容摘要。更新 PR 会生成新的出战版本。GitHub 检查提供排队与预检状态。工作流结束后，裁判归档 completed 或 failed 的终态版本。静态页面按 commit 列出结果并链接可用的正式回执。

## S2 自组牌与社区运营

在投稿根目录添加 `deck.json` 可参加 S2 自组牌试跑。赛季采用相同的 BOT 协议和资源预算。选牌、校验、固定陪练和回执字段见 [S2 组牌说明](seasons/s2-deckbuild/README.md)。作品来源声明、重复投稿、撤榜、复测与申诉流程见 [社区运营规则](COMMUNITY.md)。
