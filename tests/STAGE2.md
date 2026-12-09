# 阶段 2 本地验收

2026-12-09 在 Linux / WSL 的独立 checkout 验证实现提交 `b1daf0e`。运行环境使用仓库锁定的 CRForge、Java 21、Python 3.12 及 S0 BOT 镜像。真实外部账号 Fork PR、自托管 runner 和 GitHub Pages 部署留待线上环境就绪后验收。

## 投稿与评测

`python -B -m tests.pr_trial` 使用独立的 fork、上游 Git 仓库和可信 checkout，从上游 PR ref 获取指定 SHA。以下三场在每席独立的 Docker 容器中运行。以相同输入重跑，均取得原回执。

| 投稿 | 场次 ID 前缀 | 终局 tick | 皇冠 A–B | 回放帧 | gzip 字节 |
| --- | --- | ---: | ---: | ---: | ---: |
| S0 手写 | `38b98055bb94` | 3188 | 1–3 | 639 | 26214 |
| S0 ONNX | `31d6702f61af` | 2703 | 1–3 | 542 | 20889 |
| S2 自组牌 | `2105a64757bf` | 1148 | 0–3 | 231 | 10925 |

S2 回执中的 A 席牌组与投稿文件解析后的八张卡、形态、顺序及塔兵一致。将同一 PR 更新为空牌组后，重新抓取的 head 与旧事件 SHA 不符。新版本在 S2 预检被拒，原版仍显示已完成。

## 选手接口、回放与门户

- 依据 [Agent 参赛指南](../AGENT_PROMPT.md) 编写的测试 BOT 通过作者与目录检查，在宿主 Python 跑通 S0、换席及 S2。固定 CRForge 观测与协议文档的完整样例逐字段一致。
- `tests.test_training` 在同一牌组和种子下运行 weak 对 mid，逐步汇总两席在训练环境中取得的观测和正式裁判发给进程的 JSON。两条消息流摘要和终局相同。
- strong 对 mid 的独立回放样本共 1,225 帧、169 条事件，其中有 12 次技能。原 JSON 为 2,424,026 字节，gzip 后为 79,256 字节。采样和披露规则见 [回放格式](../REPLAY_FORMAT.md)。
- Chromium 158 从本机 HTTP 服务打开三场实测的静态结果，完成开发方式与 commit 筛选、BOT 档案、S0/S2 往返、嵌入 gzip 回放、事件跳转、暂停、倍速和进度拖动。
- `CR_TEST_DOCKER=1 python -B -m unittest discover -s tests` 共 42 项通过。两个 Actions 工作流用 actionlint 1.7.7 通过静态检查，检查配置声明了仓库的自托管标签 `cr-benchmark`。

运行 `tests.pr_trial` 后，站点位于 `$CR_BENCH_RUNTIME/pr-trial/site`。默认运行目录为仓库内的 `.runtime`。启动以下本地服务即可浏览结果和回放。

```bash
python -m http.server 8000 --bind 127.0.0.1 --directory "${CR_BENCH_RUNTIME:-.runtime}/pr-trial/site"
```
