# 阶段 2.5 双赛道验收

2026-12-09 在 Linux / WSL 的独立仓库中测试。前置线上联调使用了真实 Fork PR #2 的两个版本，见[阶段 2 记录](STAGE2.md#真实-fork-pr-线上验收)。本阶段使用本地 Git fork、上游 PR ref 和可信 checkout，走与线上相同的预检、隔离裁判、回执归档和静态发布入口。

## 隔离对局与故障

以下四场在 S1 更名提交 `f51032e` 上从本地 PR ref 重新评测。编译使用 Dockerfile.compiler 锁定的 GCC 14 Bookworm 镜像（基础镜像摘要前缀 `a689e29bc3ad`，本机构建镜像 ID 前缀 `0634042c26f0`），运行使用锁定的 S1 CPU 镜像、CRForge 16.635.8、JDK 21 和 Python 3.12。

| 投稿场景 | 场次 ID 前缀 | 结果 | 终局 tick |
| --- | --- | --- | ---: |
| S1 C++ 编译报错 | `d7f3b675aefa` | A 席 `compile_error` | — |
| S1 C++ 对 C++ | `34ed6cffb7f4` | 皇冠 2–1 | 4494 |
| S1 ONNX 对 ONNX | `2f37f38f7464` | 皇冠 1–0 | 4834 |
| S2 自组牌 C++ 对 C++ | `e7e465c1213d` | 皇冠 0–2 | 3601 |

四场重跑均取回相同摘要的回执，Release 格式的 ZIP 通过打包和恢复。S2 的牌序及形态与投稿文件一致，后续提交的非法牌组在预检被拒。三个独立编译样本分别触发 `compile_error`、`compile_timeout`、`illegal_include`，故障容器清理后正常 BOT 成功编译并完成握手。超时样本使用正常模板，将测试编译时限缩短为 0.5 秒。

## 选手与观众入口

- 一个 Coding Agent 按提示词 B 和 A 编写固定牌池作品 `fixture__prompt25`，在圣水足够时向较弱的敌方公主塔方向出牌。作品通过 `check.py --author fixture`，包摘要为 `933692a465a88c6480790a2086f257ea54a8853e5191027005e06db2526a87dc`。用正式编译镜像执行 `check.py --author fixture --smoke`，与 C++ 官方陪练完赛，皇冠 1–2，终局 tick 3601，场次 `e2e22836154e`。另以 GCC 13.3 编译同一作品并与 ONNX 模板跨赛道对照，皇冠 2–1。
- Chromium 158 在生成的门户切换 C++ 和 ONNX 赛道，核对两个版本和逐局列表，使用旧格式的提交 SHA 链接直达模型赛道，打开页内回放、跳转事件并以四倍速播放。另将阶段 2 的三条完赛和一条预检失败记录按原内容归档、恢复并发布到历史视图。
- 55 项回归测试全部通过，覆盖双席位图、协议、CRForge、资源限制、赛道预算、故障清理、回执与发布。两份 GitHub Actions 工作流通过 actionlint 1.7.7。

## 复验命令

按 [README](../../README.md) 准备镜像和 CRForge 后，在仓库根目录执行以下命令。首条命令需要宿主机也提供 g++，用于独立的 SDK 契约测试。

```bash
CR_TEST_DOCKER=1 python -B -m unittest discover -s tests -v
CR_BENCH_RUNTIME="$PWD/.runtime/stage2-5-acceptance" python -B -m tests.pr_trial
python -m http.server 8000 --bind 127.0.0.1 --directory .runtime/stage2-5-acceptance/pr-trial/site
```
