# S0 阶段 1 验收

本机已跑通从 Git 投稿快照到独立 CRForge 对局、故障回执和静态结果页的流程。S0 网络基线采用 MoonlightCR 的 PPO_BASIC_128。

| 验收项 | 实测结果 |
| --- | --- |
| 裁判与资产 | 从上游 GitHub 的 `81c05ce3` 拉取 CRForge，从游戏 CDN 重建 `16.635.8` 数据表。在空 Gradle 缓存和独立 Python 3.12 venv 上从公网冷构建耗时 5 分 42 秒。JAR、Python 桥和数据表摘要与本地独立构建一致。固定回归包括两次出牌和一次英雄技能，终局 tick 6133，皇冠 0–1。 |
| 本地与隔离回归 | 独立 checkout 用自己的 Python venv、Java 21 和已核验的引擎运行。在 p01 对 p02、种子 1 的弱对中整局，两侧的公开报文、动作和引擎动作回执合并摘要均为 `508d8ff359955e7d7ad0e578d9cfba03eaaddc85db102faef50121a468ce9d1b`，第 2512 tick 结束，A 对 B 皇冠 0–3。 |
| 公开协议 | 1,442 条真实消息往返，检查 3,322,368 个合法落点位、稳定实体 ID、未知血量和迟到的公开事件。独立复跑报文摘要一致。 |
| 手写 BOT | 32 场同卡组换席对照，中对弱 13 胜，强对中 11 胜。另用 30 场让每档 BOT 分别用遍 Top 20，全部完赛。 |
| 网络接口 | 已随仓库提供 1,666 个词表 ID、卡牌及效果矩阵和费用表，均按冻结输入合同校验。Basic PPO128 权重通过 120 步 PyTorch/ORT 对照和 20 套卡组完赛检查。使用正式模型入口复跑，扩展固定局面的 342 步中有 320 步动作一致，首次分歧在 tick 685，两条路径对三档陪练共 6/6 完赛。 |
| 投稿与页面 | 临时 Git 仓库中的手写和 ONNX 投稿分别通过作者、路径、完整提交和内容摘要预检。两个独立容器共同对局，均以 1–3 结束，分别在 tick 3188 和 2703。两个版本都能在页面定位到唯一回执，重复评测读取同一摘要。 |
| 隔离和恢复 | 确认每席以 UID 65534 运行，投稿目录只读，容器仅有回环接口。死循环、非法 JSON、内存超限得到 `decision_timeout`、`invalid_json`、`out_of_memory` 回执。对已开始决策的裁判主管进程发送 SIGKILL，复跑将第一次尝试标为 interrupted，第二次完赛，第三次直接取回同一份正式回执。 |

协议计时、分牌组强度与模型实验可在对应记录查看。[PUBLIC 和手写试跑](PREVIEW_VALIDATION.md) · [网络适配、误差与对照](../../bots/moonlight_ppo_basic_128/README.md) · [引擎构建与回归](../../engine/README.md)

该权重的原始记录保留了误差、覆盖范围、逐步动作和陪练结果。[同张量等价性](../../tests/evidence/basic-ppo128-equivalence.json) · [双观测与陪练](../../tests/evidence/basic-ppo128-public-full.json)

## 首次安装计时

在 WSL2 从本地 Git 源重新克隆独立仓库，用新 Python 3.12 venv、空 Gradle 和游戏资源缓存，从公网获取依赖、CRForge 源码及数据，无缓存构建参赛镜像并完成默认首局，共用 **6 分 25 秒**。其中宿主依赖 23 秒，引擎与数据表 301 秒，参赛镜像 52 秒，隔离对局 8 秒。对局在 tick 2512 以 0–3 结束，完整公开消息与动作回执摘要与已有环境一致。

机器已具备 Git、JDK 21、Docker 和锁定的 Python 基础镜像层。WSL 的系统 Python 缺少 ensurepip，本次使用已安装的 pip 向空 venv 引导安装依赖。公网仓库下载与外部选手操作时间仍需在发布后核验。[逐步用时与回执标识](../../tests/evidence/first-run.json)

## 复核入口

```bash
CR_TEST_DOCKER=1 python -B -m unittest discover -s tests -v
python -B -m tests.pr_trial
python -B -m tests.sandbox_acceptance
python -B -m tests.preview_validation --only protocol
```

在本机目标 checkout 中，已缓存的裁判可使用 `JAVA_HOME="$PWD/.runtime/jdk" .venv/bin/python workspace/play.py` 启动。首次安装按根 README 的公开依赖步骤操作。

## 线上发布

公开项目位于 [Sterling-Wong/CR-online-benchmark](https://github.com/Sterling-Wong/CR-online-benchmark)。默认分支为 `main`。已验证匿名 Git 客户端可获取项目。PPO_BASIC_128 通过 Docker PUBLIC 整局验收，对弱档在 tick 1888 以 3–1 获胜。本地准备好的 ONNX 压缩包 SHA-256 为 `f8614087df5dfbfe8337e7b64ba31da371333fcaaf81909321e4959bd86cfe95`。
