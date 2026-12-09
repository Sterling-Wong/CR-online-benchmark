# 给 Coding Agent 的参赛提示词

已有 C++ 或 ONNX 作品，使用[提示词 A](#提示词-a-提交已有作品)。想从零写一个手写 C++ BOT，先发[提示词 B](#提示词-b-从零开发-c-bot)，再接上提示词 A。模型训练和导出入口见[文末](#模型训练与本地调试)。

在 Linux x86-64 或 WSL2 中准备 GitHub 账号、Python 3.12、JDK 21 和 Docker Engine。使用宿主模式调试自己写的作品时，C++ 赛道需要支持 C++20 和静态链接的 GCC，模型赛道需要 Python 的锁定运行依赖。

## 提示词 A 提交已有作品

```text
请帮我向 Sterling-Wong/CR-online-benchmark 投稿一个《皇室战争》BOT，最终交付一个 Pull Request。

一、确认赛道与来源
- 阅读 README.md、RULES.md、PROTOCOL.md 和 COMMUNITY.md。若当前还没有本仓库，在我的 GitHub 账号下创建 fork 后克隆。先确认实际 GitHub 登录名和作品标识。
- 和我确认赛道、展示名称、源码位置、开发方式 method、源码与资产的来源及许可。已有 C++ 作品走 code，入口为 bot.cpp，填写 weights_source: null。已有 ONNX 作品走 model，需要 Python 入口与完整的 .onnx 文件，写清权重来源、版本与许可。
- 确认选择 S1 固定牌池还是 S2 自组卡组。S2 需要阅读 seasons/s2-deckbuild/README.md 并提交单套 deck.json 或五套 decks.json。

二、打包
- 从最新 main 新建分支，在 submissions/<GitHub登录名>__<作品标识>/ 放置作品。作品标识用 ASCII 字母、数字、下划线和连字符，并以字母或数字开头。
- 填写 meta.json 的 track、name、entrypoint、method、code_source、weights_source、license、written_by、model、tool、based_on、description。有第三方或官方示例代码时，如实声明来源，保留其许可。
- code 可有同包头文件，整个包最多 32 个文件、1 MiB。使用官方 C++ SDK 时引用 cr_arena.hpp 和 cards.hpp，不把它们或 cr_main.cpp 复制进投稿。
- model 参考 workspace/templates/onnx/README.md 与 bot.py，通过 Python SDK 从公开观测构造模型输入，用 ONNX Runtime CPU 推理。整个包最多 256 个文件、100 MiB。不要提交依赖安装脚本或 Git LFS 指针。
- PR 只能改这一个投稿目录。不要修改裁判、协议、SDK、官方 BOT、赛季资源、测试或工作流来让作品通过。

三、体检
- 先运行 python workspace/doctor.py 核对环境。再运行 python workspace/challenge.py <投稿目录> --fast --workers 2，对照逐对手战绩、耗时与预估 BT 分数，保留 summary.md。
- 在仓库根目录运行 python workspace/check.py submissions/<GitHub登录名>__<作品标识> --author <GitHub登录名> 进行预检。
- 按 README.md 准备 CRForge 和所用赛道的镜像后，再用同一命令加 --smoke，与陪练完成四局对称体检。调试自己的可信代码也可使用 --smoke --local，如实记录运行模式。
- 核对回执里的 status、场次 ID、终局、实际卡组和赛道。修复作品目录中的错误后重跑。遇到依赖或运行环境缺失时，说明已经通过的检查和还缺的验证。

四、提交
- 公开提交前向我展示改动文件、meta.json、可选的 deck.json、许可、体检证据、PR 标题和正文，征得我明确同意。
- 获得同意后仅提交这份作品目录，推送到我的 fork，向 Sterling-Wong/CR-online-benchmark 的 main 发 PR。使用 GitHub CLI 时用 --body-file 指向仓库外的正文文件。没有 GitHub CLI 时提供创建 PR 的链接、标题和正文。
- 回报 PR 地址和赛道结果页。GitHub 上先跑静态预检，维护者为当前版本添加 benchmark-approved 标签后触发隔离评测。状态、回执与已公开的回放可按 commit 在对应赛道查找。

检查公开内容中没有密钥、令牌、本机绝对路径或其他隐私信息。不要代发未获同意的评论或 Issue。
```

## 提示词 B 从零开发 C++ BOT

把这段放在提示词 A 前面。默认参加 S1 固定牌池，也可指定 S2 自组卡组。

```text
请从零实现一个 C++20 手写 BOT，参加 code 赛道的 S1 固定牌池试跑，完成验证后衔接下方的提示词 A。

1. 读 README.md、RULES.md、PROTOCOL.md 和 seasons/s1-preview/CARDS.md。再读 workspace/cpp/cr_arena.hpp、workspace/cpp/cards.hpp、workspace/cpp/template.cpp 和 bots/weak/bot.cpp。
2. 按提示词 A 创建唯一的投稿目录，从 workspace/cpp/template.cpp 复制出 bot.cpp，参考 submissions/_example/s1-code/meta.json 写元数据。仅在投稿目录内开发，源码来源写明使用了官方模板。
3. 实现 void init(int seat) 和 cr::Action decide(const cr::Observation& obs)。从 obs.own_player() 读取本席，使用 obs.legal_cells(slot) 或 obs.is_legal_cell(slot, col, row) 选合法落点。0 席朝大 y 进攻，1 席朝小 y 进攻。需要技能时核对公开动作窗口及相应实体。有合法目标时返回 cr::play(slot, col, row) 或 cr::activate_ability(entity_id, ability_id)，其余局面返回 cr::wait()。日志写 stderr，stdout 由 SDK 管理。
4. 先以能稳定完赛的简单策略起步。用 python workspace/cpp/build.py <投稿目录> --output <临时路径> 检查编译，再用 workspace/check.py --smoke 与官方 C++ 陪练对打。用 workspace/play.py 将双方席位互换，在相同卡组和种子下比较结果。单步预算为 200 ms。
5. 根据回执与可公开回放定位失误，按同一批卡组、种子和席位迭代。向我汇报策略、体检命令、胜负、皇冠、终局 tick 和场次 ID。随后按提示词 A 完成版本检查及投稿流程，已经明确的作品信息沿用当前选择。
```

## 模型训练与本地调试

[workspace/training.py](workspace/training.py) 的 `PublicEnv` 下发与裁判协议一致的观测。先在 `with PublicEnv() as env:` 中调用 `env.reset(deck_a, deck_b, seed)` 获取初始观测，再调用 `env.step(action_a, action_b)` 推进对局。训练结束后，按 [ONNX 模板说明](workspace/templates/onnx/README.md) 导出模型，通过提示词 A 的 model 流程打包。

```bash
python -B -m unittest tests.test_training tests.test_engine_crforge tests.test_protocol -v
```

## 提示词 C 从零训练 ONNX 模型

请使用固定版本的 CRForge，以两席公开观测训练一个 CPU ONNX BOT。先运行环境自检，在作者环境安装训练示例使用的 ONNX 依赖。以 `python workspace/templates/onnx/train_example.py --workers 2 --output submissions/<登录名>__<标识>` 跑通并行采样、拟合、导出和数值核对。使用自己的算法迭代时记录数据、种子、损失与权重来源。S2 可按己方八张基础卡 ID 的排序选择同目录的专用模型。通过四局体检，用 challenge.py 做标准档评估，将 summary.md 和训练条件写入 PR，随后执行提示词 A。

## 统一开赛提示词

请在相同仓库提交、赛季、赛道、训练时长、可用资产、推理预算和练习种子段下开发参赛作品。开工前按 CONDITIONS.md 记录条件，结束时交付可运行的包、来源声明、复现命令、四局体检和标准档战绩。阶段三正式评测固定同一 PR head，S1 先打 144 局再补至 600 局，S2 先打 120 局再补至 300 局。

[English prompts](AGENT_PROMPT_en.md)
