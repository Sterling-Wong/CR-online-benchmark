# A · 打包、体检与投稿

> 适用场景：代码或模型已经可以运行，准备规范打包、完成本地验证并向 `Sterling-Wong/CR-online-benchmark` 提交 Pull Request。

---

## 第 1 步：核对身份、赛道与来源

1. 沿用已选的赛季、赛道与作品信息；若本地尚未克隆本仓库，先在用户 GitHub 账号下 Fork 后克隆，确认实际 **GitHub 登录名** 与 **作品标识**。
2. 补齐仍缺失的作品信息：展示名 `name`、开发方式 `method`、代码与权重的来源及开源许可。
   - **手写赛道（`code`）**：入口固定 `bot.cpp`，`weights_source` 填 `null`。
   - **模型赛道（`model`）**：入口为同包 Python 文件，须包含完整 `.onnx` 文件并写清权重来源、版本与许可。
3. 提交前按 [RULES.md](../RULES.md) 核对赛制与完整预算；涉及第三方署名、许可或撤榜/复测规则时按需查阅 [COMMUNITY.md](../COMMUNITY.md)。S2 阵容细则见 [S2 组牌说明](../../../seasons/s2-deckbuild/README.md)。

---

## 第 2 步：规范打包（严守包体红线）

从最新 `main` 新建分支，将作品放入唯一目录：`submissions/<s1或s2>/<GitHub登录名>__<作品标识>/`（作品标识仅含 ASCII 字母、数字、下划线、连字符，且以字母或数字开头）。

### 必填 `meta.json` 字段
`track`、`name`、`entrypoint`、`method`、`code_source`、`weights_source`、`license`、`written_by`、`model`、`tool`、`based_on`、`description`（可另附 ≤ 64 KiB 的 UTF-8 `NOTES.md` 介绍思路）。使用官方模板或第三方代码时如实声明并保留其许可。

### 赛道包体限制

| 项目 | 手写 C++ 赛道（`code`） | ONNX 模型赛道（`model`） |
| --- | --- | --- |
| 文件数与体积上限 | 最多 `32` 个文件、总计 `≤ 1 MiB` | 最多 `256` 个文件、总计 `≤ 100 MiB` |
| 禁止夹带 | 禁止模型权重；**不要把官方 `cr_arena.hpp`、`cards.hpp`、`cr_main.cpp` 复制进投稿** | 禁止依赖安装脚本（如 `requirements.txt`）、禁止 Git LFS 指针 |
| PR 改动边界 | **整个 PR 只能改这一个投稿目录**；严禁修改裁判、协议、SDK、官方 BOT、赛季配置、测试或工作流 | 同左 |

---

## 第 3 步：本地环境体检与测强

在仓库根目录依次执行（调试**自己写的可信代码**且本机无 Docker 时可加 `--local`，并在汇报中如实注明）：

```bash
# 1. 环境自检
python workspace/doctor.py

# 2. 静态预检（目录、文件限制、meta.json、S2 阵容）
python workspace/check.py submissions/<赛季>/<登录名>__<标识> --author <登录名>

# 3. 四局对称体检（与官方陪练打 4 局，验证编译/加载与完赛稳定性）
python workspace/check.py submissions/<赛季>/<登录名>__<标识> --author <登录名> --smoke

# 4. 本地测强与失利诊断（--fast 快速估分；标准档省略 --fast；同版本同条件结果可直接复用）
python workspace/challenge.py submissions/<赛季>/<登录名>__<标识> --fast --workers 2
```

核对回执里的 `status`、场次 ID、终局、实际卡组与赛道；结合 `summary.md` 的 **满费溢出占比、技能可用未释放步数、最弱 3 套卡组及负局回放**（用 `python workspace/inspect_replay.py <回放路径>` 查看）修复问题后重跑。如因本地缺少环境无法完成某项检查，须向用户如实说明“已通过哪些、还缺哪些”。若本次开启了标准限时评测计时器，完成最终核验后运行 `python workspace/timer.py finish` 导出 `.runtime/timer/` 下的 `timeline.json` 与 `conditions-draft.md`（切勿复制到投稿目录内）。

---

## 第 4 步：征得用户同意后提交 PR

1. **公开提交前先汇报并征求明确同意**：向用户完整展示改动文件清单、`meta.json`、可选的 `deck.json`/`decks.json`、许可证、本地体检与 `summary.md` 证据，以及拟提交的 PR 标题和按 [PR 模板](../../../.github/PULL_REQUEST_TEMPLATE.md) 起草的正文。
2. **隐私与安全检查**：确认所有待提交内容中**不含任何密钥、令牌、本机绝对路径或其他隐私信息**；不要代用户发表未获同意的评论或 Issue。
3. **推送并发起 PR**：获得用户明确同意后，仅提交这一个投稿目录，推送到用户的 fork，向 `Sterling-Wong/CR-online-benchmark` 的 `main` 发起 PR（使用 `gh` 时用 `--body-file` 指向仓库外的正文文件；若无 `gh`，提供创建 PR 的链接、标题和正文供用户一键提交）。
4. **回报结果**：贴出 PR 地址与对应赛道结果页。提醒用户：PR 打开后会先跑静态预检，维护者审查当前 commit 并加上 `benchmark-approved` 标签后自动触发云端隔离评测；评测结束后可按 commit 查询状态、回执与公开回放。
