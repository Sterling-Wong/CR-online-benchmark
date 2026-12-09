# 阶段 2 验收

2026-12-09 在 Linux / WSL 的独立 checkout 验证实现提交 `b1daf0e`。运行环境使用仓库锁定的 CRForge、Java 21、Python 3.12 及 S0 BOT 镜像。下列本地记录保留该提交的结果。线上评测使用 GitHub 托管的 Ubuntu 24.04，联调记录见文末。

## 投稿与评测

`python -B -m tests.pr_trial` 使用独立的 fork、上游 Git 仓库和可信 checkout，从上游 PR ref 获取指定 SHA。以下三场在每席独立的 Docker 容器中运行。以相同输入重跑，均取得原回执。

| 投稿 | 场次 ID 前缀 | 终局 tick | 皇冠 A–B | 回放帧 | gzip 字节 |
| --- | --- | ---: | ---: | ---: | ---: |
| S0 手写 | `38b98055bb94` | 3188 | 1–3 | 639 | 26214 |
| S0 ONNX | `31d6702f61af` | 2703 | 1–3 | 542 | 20889 |
| S2 自组牌 | `2105a64757bf` | 1148 | 0–3 | 231 | 10925 |

S2 回执中的 A 席牌组与投稿文件解析后的八张卡、形态、顺序及塔兵一致。将同一 PR 更新为空牌组后，重新抓取的 head 与旧事件 SHA 不符。新版本在 S2 预检被拒，原版仍显示已完成。

## 选手接口、回放与门户

- 依据 [Agent 参赛指南](../../AGENT_PROMPT.md) 编写的测试 BOT 通过作者与目录检查，在宿主 Python 跑通 S0、换席及 S2。固定 CRForge 观测与协议文档的完整样例逐字段一致。
- `tests.test_training` 在同一牌组和种子下运行 weak 对 mid，逐步汇总两席在训练环境中取得的观测和正式裁判发给进程的 JSON。两条消息流摘要和终局相同。
- strong 对 mid 的独立回放样本共 1,225 帧、169 条事件，其中有 12 次技能。原 JSON 为 2,424,026 字节，gzip 后为 79,256 字节。采样和披露规则见 [回放格式](../guide/REPLAY_FORMAT.md)。
- Chromium 158 从本机 HTTP 服务打开三场实测的静态结果，完成开发方式与 commit 筛选、BOT 档案、S0/S2 往返、嵌入 gzip 回放、事件跳转、暂停、倍速和进度拖动。
- `CR_TEST_DOCKER=1 python -B -m unittest discover -s tests` 共 42 项通过。两个 Actions 工作流用 actionlint 1.7.7 通过静态检查，检查配置声明了仓库的自托管标签 `cr-benchmark`。

运行 `tests.pr_trial` 后，站点位于 `$CR_BENCH_RUNTIME/pr-trial/site`。默认运行目录为仓库内的 `.runtime`。启动以下本地服务即可浏览结果和回放。

```bash
python -m http.server 8000 --bind 127.0.0.1 --directory "${CR_BENCH_RUNTIME:-.runtime}/pr-trial/site"
```

## 真实 Fork PR 线上验收

2026-12-09，外部账号 `edges-wagers8c-gc6vv6x` 在同一个草稿 PR 连续提交两版 S0 手写 BOT。第一版优先在左路下牌，第二版改为右路。主仓维护者分别审核两个提交并添加 `benchmark-approved`。[投稿 PR #2](https://github.com/Sterling-Wong/CR-online-benchmark/pull/2)

| 提交 | 审批前 | 审批后 | 终局 tick | 帧数 | 事件 |
| --- | --- | --- | ---: | ---: | ---: |
| [`c8bf683`](https://sterling-wong.github.io/CR-online-benchmark/?version=c8bf6830a8f80cd2fdd5d8b696e3f321ae07d115) | [只运行预检](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48234502916) | [评测、归档、发布成功](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48235027272/attempts/1) | 3188 | 639 | 54 |
| [`eb8caf1`](https://sterling-wong.github.io/CR-online-benchmark/?version=eb8caf1fe7235e889055c93d27c85a1f65d6d2cc) | [只运行预检](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48235525211) | [评测、归档、发布成功](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48235626241/attempts/1) | 3601 | 722 | 64 |

第二版推送时保留着第一版的审批标签。更新事件只运行预检，维护者移除并重新添加标签后才启动评测。两版在 Pages 各有一条场次记录，公开回执与归档相符，gzip 回放与归档逐字节一致。在 Chromium 中打开两版回放，均可跳转到事件并以四倍速播放、暂停。[线上门户](https://sterling-wong.github.io/CR-online-benchmark/) · [历史 Release](https://github.com/Sterling-Wong/CR-online-benchmark/releases/tag/cr-benchmark-history-v1)

重跑第二版的完整审批工作流时，裁判从 Release 恢复已验证的回执，跳过了运行环境构建和对局。重跑前后两份 Release 资产的 ID、ZIP 摘要、回执摘要和回放摘要相同，Pages 仍显示两个版本、两场对局。[第二次运行](https://github.com/Sterling-Wong/CR-online-benchmark/actions/runs/48235626241/attempts/2)
