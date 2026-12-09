# A · 打包、体检与投稿

```text
请帮我向 Sterling-Wong/CR-online-benchmark 投稿一个《皇室战争》BOT，最终交付一个 Pull Request。

一、确认赛道与来源
- 阅读 README.md、docs/guide/RULES.md、docs/guide/PROTOCOL.md 和 docs/guide/COMMUNITY.md。若当前还没有本仓库，在我的 GitHub 账号下创建 fork 后克隆。先确认实际 GitHub 登录名和作品标识。
- 和我确认赛道、展示名称、源码位置、开发方式 method、源码与资产的来源及许可。已有 C++ 作品走 code，入口为 bot.cpp，填写 weights_source: null。已有 ONNX 作品走 model，需要 Python 入口与完整的 .onnx 文件，写清权重来源、版本与许可。
- 确认选择 S1 固定牌池还是 S2 自组卡组。S2 需要阅读 seasons/s2-deckbuild/README.md 并提交单套 deck.json 或五套 decks.json。

二、打包
- 从最新 main 新建分支，在 submissions/<赛季>/<GitHub登录名>__<作品标识>/ 放置作品。作品标识用 ASCII 字母、数字、下划线和连字符，并以字母或数字开头。
- 填写 meta.json 的 track、name、entrypoint、method、code_source、weights_source、license、written_by、model、tool、based_on、description。有第三方或官方示例代码时，如实声明来源，保留其许可。
- code 可有同包头文件，整个包最多 32 个文件、1 MiB。使用官方 C++ SDK 时引用 cr_arena.hpp 和 cards.hpp，不把它们或 cr_main.cpp 复制进投稿。
- model 参考 workspace/templates/onnx/README.md 与 bot.py，通过 Python SDK 从公开观测构造模型输入，用 ONNX Runtime CPU 推理。整个包最多 256 个文件、100 MiB。不要提交依赖安装脚本或 Git LFS 指针。
- PR 只能改这一个投稿目录。不要修改裁判、协议、SDK、官方 BOT、赛季资源、测试或工作流来让作品通过。

三、体检
- 先运行 python workspace/doctor.py 核对环境。再运行 python workspace/challenge.py <投稿目录> --fast --workers 2，对照逐对手战绩、耗时与预估 BT 分数，保留 summary.md。
- 在仓库根目录运行 python workspace/check.py submissions/<赛季>/<GitHub登录名>__<作品标识> --author <GitHub登录名> 进行预检。
- 按 README.md 准备 CRForge 和所用赛道的镜像后，再用同一命令加 --smoke，与陪练完成四局对称体检。调试自己的可信代码也可使用 --smoke --local，如实记录运行模式。
- 核对回执里的 status、场次 ID、终局、实际卡组和赛道。修复作品目录中的错误后重跑。遇到依赖或运行环境缺失时，说明已经通过的检查和还缺的验证。

四、提交
- 公开提交前向我展示改动文件、meta.json、可选的 deck.json、许可、体检证据、PR 标题和正文，征得我明确同意。
- 获得同意后仅提交这份作品目录，推送到我的 fork，向 Sterling-Wong/CR-online-benchmark 的 main 发 PR。使用 GitHub CLI 时用 --body-file 指向仓库外的正文文件。没有 GitHub CLI 时提供创建 PR 的链接、标题和正文。
- 回报 PR 地址和赛道结果页。GitHub 上先跑静态预检，维护者为当前版本添加 benchmark-approved 标签后触发隔离评测。状态、回执与已公开的回放可按 commit 在对应赛道查找。

检查公开内容中没有密钥、令牌、本机绝对路径或其他隐私信息。不要代发未获同意的评论或 Issue。
```
