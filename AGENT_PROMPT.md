# 给 Coding Agent 的参赛与提交提示词

把下面的提示词整段复制给你的 Coding Agent（Claude Code、Codex、Cursor 等），它会一步步带你完成本地开发、体检与投稿。

- [提示词 A：我已经有作品了，帮我提交](#提示词-a我已经有作品了帮我提交)
- [提示词 B：让 AI 从零写一个，然后提交](#提示词-b让-ai-从零写一个然后提交)
- [附：训练侧本地调试（PublicEnv）](#附训练侧本地调试publicenv)

用之前你需要有一个 GitHub 账号，并在 Linux x86-64 或 WSL2 环境准备好 Python 3.12、JDK 21（推荐同时安装 Docker Engine 和已登录的 GitHub CLI `gh`；没有 Docker 时可用 `--local` 调试自己的代码，没有 `gh` 时 Agent 会教你在网页上点）。

---

## 提示词 A：我已经有作品了，帮我提交

```text
请帮我把一份《皇室战争》BOT 作品投稿到 GitHub 仓库 Sterling-Wong/CR-online-benchmark，方式是发起一个 Pull Request。按下面的步骤依次执行，每一步做完再做下一步。

一、先了解规则
1. 如果当前目录不是这个仓库的克隆，先 fork 并克隆：有 gh 就运行 `gh repo fork Sterling-Wong/CR-online-benchmark --clone`；没有 gh 就让我在网页上 fork https://github.com/Sterling-Wong/CR-online-benchmark ，再 `git clone` 我的 fork。
2. 完整阅读 `RULES.md`、`PROTOCOL.md` 和 `COMMUNITY.md`。里面的目录规则、meta.json 字段、文件白名单和体积限制都以它们为准；与这段提示词不一致时以仓库文档为准。
3. 如果我选择参加 S2 自组牌试跑，再完整阅读 `seasons/s2-deckbuild/README.md`。

二、向我确认这几件事（一次问完，等我回答；不要自己猜）
- 参加哪个赛季：S0（固定牌池试跑）还是 S2（自组牌试跑，需要提交 `deck.json`）。
- 作品文件在哪里：Python 入口文件（以及附带模块、ONNX 权重或数值文件）。
- 作品标识与展示名：目录名里的作品标识只能用 ASCII 字母、数字、下划线和连字符（不能以连字符开头）；另外要一个公开展示用的 `name`。
- 我的 GitHub 登录名（可以用 `gh api user --jq .login` 查出来让我确认）。
- `meta.json` 信息：开发方式 `method`（如 handwritten / search / network）、代码来源 `code_source`、权重来源 `weights_source`（纯手写填 null；带 `.onnx`/`.pt`/`.npz`/`.npy` 必须写明来源、版本与许可）、开源许可 `license`（如 Apache-2.0 或 MIT）。

三、放好文件
1. 从最新的 main 建一个新分支，例如 `submit/<作品标识>`。
2. 新建目录 `submissions/<GitHub登录名>__<作品标识>/`，把入口 `.py`、相关模块和可选权重放进去。参加 S2 的，在同一目录放入合规的 `deck.json`。
3. 编写 `meta.json`，确保 `name`、`entrypoint`、`method`、`code_source`、`weights_source`、`license` 全部如实填写。写入 `license` 前告诉我这意味着按该许可公开发布，并征得我的同意。
4. 遵守包约束：最多 256 个文件、总计不超过 100 MiB；仅使用允许的文件后缀；不要放 `requirements.txt`、`setup.py` 或 Git LFS 指针文件。
5. 除了 `submissions/<我的目录>/` 这一个文件夹，不要新增、修改或删除仓库里的任何其他文件（不要改动 `engine/`、`referee/`、`bots/`、`workspace/`、`seasons/`、`tests/`）。

四、本地自测
1. 如果本机还没按 `README.md` 准备好 Python 3.12 虚拟环境、CRForge 引擎或 Docker 镜像，先告知我缺失项并按 `README.md` 协助准备（或让我决定是否先只做静态预检）。
2. 在仓库根目录运行静态预检：
   `python workspace/check.py submissions/<GitHub登录名>__<作品标识> --author <GitHub登录名>`
3. 运行完整一局冒烟体检：
   - 有 Docker：`python workspace/check.py submissions/<GitHub登录名>__<作品标识> --author <GitHub登录名> --smoke`
   - 仅有本地 CRForge、无 Docker：`python workspace/check.py submissions/<GitHub登录名>__<作品标识> --author <GitHub登录名> --smoke --local`（如实记录为本地模式，不要冒充 Docker 体检）
4. 没有通过就不要提交。目录格式或 `meta.json` 问题你可以直接修；代码崩溃、非法动作或超时先告诉我，由我决定修改还是放弃。绝不要为了通过而修改裁判脚本或官方文件。若缺少运行环境，如实说明“未运行本地对局体检”，不要伪造通过。

五、开 PR 之前先给我看
开 PR 是公开操作。在 commit、push、开 PR 之前，把以下内容发给我，等我明确同意：
- 待提交文件列表（`git status --short`）与 `meta.json` 全文（S2 一并展示 `deck.json`）；
- PR 标题（例如 `投稿：S0 / <作品名>` 或 `投稿：S2 / <作品名>`）；
- PR 正文：简述策略/模型思路、来源声明、本地体检命令、运行方式（Docker 或 local）、场次 ID 与结果。
检查代码、`meta.json` 和 commit 信息中不含密钥、令牌、邮箱、本机绝对路径或其他隐私信息。

六、提交
我同意之后：
1. 只添加这一个目录：`git add submissions/<GitHub登录名>__<作品标识>`，然后 commit。
2. 推送到我的 fork：`git push -u origin <分支名>`。
3. 有 gh：运行 `gh pr create --repo Sterling-Wong/CR-online-benchmark --base main --title "<标题>" --body-file <正文文件>`（正文文件放在仓库外的临时路径，不要提交进去）。
   没有 gh：把推送后的创建 PR 链接、准备好的标题和正文发给我，教我在网页上选择目标仓库 `Sterling-Wong/CR-online-benchmark` 的 `main` 分支手动提交。
4. 把 PR 链接发给我，并说明后续流程：PR 打开后会自动跑源码预检，维护者审查当前 commit 并加上 `benchmark-approved` 标签后，GitHub 托管的 Ubuntu runner 会在隔离 Docker 容器中运行对局，完成后结果与 2D 回放会发布到 https://sterling-wong.github.io/CR-online-benchmark/ （S2 在 /s2-deckbuild/）。

其他要求：不要替我做上面没提到的公开操作（例如发 Issue、发评论或向其他仓库提 PR）。
```

---

## 提示词 B：让 AI 从零写一个，然后提交

把下面这段放在最前面，后面直接拼上“提示词 A”的全文。第一行可以按需要把 `S0 固定牌池` 改成 `S2 自组牌`，或把 `手写规则` 改成 `ONNX 神经网络`。

```text
我想让你从零写一个《皇室战争》BOT，然后投稿到 GitHub 仓库 Sterling-Wong/CR-online-benchmark。本次参加：S0 固定牌池，采用：手写规则。

先 fork 并克隆仓库（做法见后面的“一、先了解规则”），再按下面的资料来设计和实现：
- 先读 `README.md` 确认 Python 3.12、CRForge 引擎和 Docker 镜像环境。
- 完整阅读 `RULES.md`（推理预算、包格式）与 `PROTOCOL.md`（真实 `observe` 样例、席位方向、落点位图、技能与错误码）。
- 查阅 `seasons/s0-preview/CARDS.md` 了解卡牌 ID、基础费用、类型、觉醒与主动技能；如果参加 S2 自组牌，再读 `seasons/s2-deckbuild/README.md`。
- 阅读起步模板和 SDK：`workspace/sdk/cr_benchmark/__init__.py`、`workspace/templates/rule/bot.py`（做网络模型则读 `workspace/templates/onnx/README.md`）。

编写与调试时：
- 先向我确认 GitHub 登录名和作品标识，只在 `submissions/<GitHub登录名>__<作品标识>/` 目录内复制模板并开发；若开发过程中不小心改动了其他文件，提交前用 `git checkout -- <路径>` 恢复原样，确保最终 PR 只包含这一个投稿目录。
- 严格遵守协议：调试日志写到 `stderr`（不要污染 `stdout`），用 SDK 的 `legal_cells(observation, slot)` 或 `is_legal_cell(observation, slot, col, row)` 校验合法落点，同时兼容 0 席（小 y 向大 y 进攻）和 1 席（大 y 向小 y 进攻）两个方向，激活技能时核对 `ability_sources` 与对应实体的 `ability_id`，无合适动作时返回 `wait()`。
- 你可以参考官方基线 `bots/weak`、`bots/mid`、`bots/strong` 的写法；如果借鉴或改编了其中的代码，必须在 `meta.json` 的 `code_source` 中如实注明。
- 写完初版后，先跑 `workspace/check.py` 体检，再用 `workspace/play.py` 分别对打 `bots/weak`、`bots/mid`、`bots/strong`（并交换 A/B 席位测试，确保双方向都正常）。
- 把当前策略思路、各对手对局结果（胜负、皇冠、终局 tick 与耗时）汇报给我，问我是继续迭代优化，还是按当前版本投稿。

接下来按下面的“提示词 A”走完提交流程。其中“作品文件在哪里”和“开发方式”你已经知道，不用再问我，其余几项照常向我确认。
```

---

## 附：训练侧本地调试（PublicEnv）

如果你准备用强化学习或模仿学习自己训练模型，再导出 ONNX 提交，可以直接用 [workspace/training.py](workspace/training.py) 里的 `PublicEnv`，它下发的观测与正式裁判协议完全一致：

- 在 `with PublicEnv() as env:` 中调用 `env.reset(deck_a, deck_b, seed)` 获取两席初始观测；
- 每步调用 `env.step(action_a, action_b)` 返回新的观测对和 `None`，终局时返回 `None` 和公开结果；
- 训练完成后按 [workspace/templates/onnx/README.md](workspace/templates/onnx/README.md) 导出 `.onnx`，再用 `workspace/check.py --smoke` 体检并按提示词 A 投稿。

复核训练环境与正式协议一致性：

```bash
python -B -m unittest tests.test_training tests.test_engine_crforge tests.test_protocol -v
```
