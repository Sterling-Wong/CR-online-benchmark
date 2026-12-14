# 社区投稿合规、争议处理与运营规则

本文档说明社区公开投稿的来源声明、许可证、重复投稿判定、申诉复测流程，以及仓库维护者的发榜运营规范。

---

## 一、面向社区投稿者

### 1. 代码、权重来源与许可证声明
- 在 `meta.json` 的 `code_source` 与 `license` 中写明原创或改编情况、上游仓库与版本、适用开源许可及第三方声明。
- 使用网络权重或数值资产时，在 `weights_source` 中写明上游发布地址、版本或 commit、许可证与再发布条件（ONNX 赛道强制要求，C++ 赛道固定为 `null`）。
- 投稿人须公开提交实际评测使用的完整文件，并按上游许可证附上必要的 `LICENSE`、`NOTICE` 与作者署名。

### 2. 版本标识与重复投稿规则
- 每份作品同时保留一个待评 PR；更新同一作品时直接推送至原 PR。新提交会重新触发静态预检，旧版本的资格赛不再适用于合并。
- 正式版本号由 PR 作者、PR 编号、完整 Git commit SHA 与逐文件内容摘要共同确定。同一作品重复提交完全相同内容时，将关闭重复 PR 或直接复用原版已验证回执。
- 不同作品基于公开代码改编时，必须明确标注上游来源与实际改动；维护者有权合并无实质差异的重复条目，同时保留申诉通道。
- S2 单作者限额与跨季总榜合并规则见 [S2 赛季规则](../../seasons/s2-deckbuild/README.md) 与 [平台正式规则](../reference/RULES.md)。

### 3. 公开结果、日志脱敏与私有诊断
- 结果门户公开展示提交状态、已校验回执、汇总耗时与授权公开的回放；排位回执保留投稿席位排序后的应答耗时，用于跨分片分位数汇总。
- 编译或运行故障仅公开脱敏、截断后的日志尾部；BOT 完整 `stderr`、逐帧计时与裁判内部诊断随临时评测机释放。
- 如需排查疑难故障，可在原 PR 提交说明并附 PR 编号、commit SHA、公开回执与 Actions 运行链接；维护者在可信环境按相同输入复跑后，经核验 GitHub 身份可通过私下渠道交付该席位的详细诊断文件。

### 4. 撤榜、复测与申诉流程
1. **撤榜（`withdrawal`）**：涉及来源不实、重复投稿、协议违规或裁判错误时，维护者在对应赛季的 `operations.json` 追加 `withdrawal` 记录；发布后受影响场次退出档案与统计，原回执仍保留下载供审计。
2. **复测（`retest`）与恢复（`reinstatement`）**：裁判或规则修订后，维护者保留原投稿、赛季、卡组、席位与种子输入，使用锁定的新版裁判与镜像生成可追溯新回执，并在 `operations.json` 中按先旧后顺关联新旧回执；需要恢复旧成绩时追加 `reinstatement`。
3. **申诉（`appeal`）**：在原投稿 PR 中说明争议点并附回执 ID、版本与公开证据（涉及私密日志时走维护者提供的私下渠道）；处理结论将在 PR 回复并以 `appeal` 记录公开公示。

---

## 二、维护者运营与发布附录

本节仅供仓库维护者参考，普通投稿者无需操作。

**资格赛按提交审批。** 每次更新 PR 后核对最新 head SHA 和静态预检结果。审核通过后添加 `benchmark-approved` 标签，若旧标签仍在，先移除再添加。只有添加标签的事件会触发资格赛，保留旧标签不会重跑。合并前确认该 PR 最新 head SHA 已有成功归档的资格赛记录。

### 1. 导出指定席位的私有诊断
在本地或可信复跑目录执行（默认读取最近一次尝试，可用 `--attempt 1` 指定）：
```bash
python -m referee.diagnostics --match <完整场次ID> --owner <核验过的登录名> --output <私有目录>/diagnostics.json
```
每行决策诊断依次记录：`tick`、消息字节数、视图投影耗时、JSON 编码耗时、应答往返耗时（单位均为纳秒）。

### 2. 运营记录（`seasons/<season>/operations.json`）
维护者通过受信任分支按处理顺序追加运营记录，每条包含唯一 `id`、`date`、`kind`（`withdrawal` / `reinstatement` / `retest` / `appeal` / `referee_change`）、公开 `summary`、可查 `reference` 及可选的 `matches` 场次 ID 列表（`withdrawal`、`reinstatement`、`retest` 必填 `matches`）。裁判修订前须先追加 `referee_change`，写明影响范围、新旧裁判版本、待重评版本与旧页面快照存档位置，并在发布新页面前备份旧产物。

### 3. 受保护分支发榜与故障重跑
- 每次评测归档后，Pages 从历史 Release 重建；仓库根目录 `LEADERBOARD.md` 由 GitHub Actions 提交仅改动该文件的 PR 更新（遵守分支保护）。资格赛与合并补赛复用同一条 PR 评论；决赛数据从独立的 `cr-benchmark-finals-v1` Release 还原至 Pages 的 `finals/`。
- 若已合并投稿在裁判启动前遭遇基础设施故障，维护者可在默认分支手动触发重跑：
  ```bash
  gh workflow run leaderboard.yml -f pr_number=<编号>
  ```
  工作流会核对合并提交、作者、资格标签、已归档资格赛与最终合并文件摘要一致后补跑。

### 4. 迁移或恢复评测与发布

- 评测与发榜由仓库变量 `CR_BENCH_RUNNER_ENABLED=true` 启用。确认默认分支为 `main`，仓库中存在 `benchmark-approved` 标签，并将 Pages 发布源设为 GitHub Actions。
- 确认 `cr-hosted-runtime-v1` 包含 `bot-image.tar.gz` 和 `SHA256SUMS`，`s0-ppo-basic-128-v1` 包含 `moonlight-ppo-basic-128-onnx-cpu.tar.gz`。托管评测会验证下载内容，并按 `Dockerfile.compiler` 构建编译镜像。准备逻辑见 [prepare-hosted.sh](../../.github/scripts/prepare-hosted.sh)。
- 恢复 `cr-benchmark-history-v1` 历史归档及其原始文件名，保留迁移前的归档备份。有已发布决赛时，同时恢复 `cr-benchmark-finals-v1`。S1 六锚点的 9,000 局校准证据单独保存在 `s1-anchors-e24-m169-v1`，恢复步骤见[主理人手册](../participant/S1_ORGANIZER.md#恢复正式校准证据)。归档读取规则见 [restore-history.sh](../../.github/scripts/restore-history.sh) 和 [restore-finals.sh](../../.github/scripts/restore-finals.sh)。
- 在发布裁判、SDK 或工具更新前，从仓库根目录运行以下回归。测试使用临时目录和模拟评测，覆盖赛程、评分、回执归档与复用、横评封箱和参赛文档链接。

  ```bash
  python -B -m unittest tests.test_competition.ScheduleTests tests.test_competition.RatingTests \
    tests.test_ranked_pipeline tests.test_s1_event tests.test_s1_opening tests.test_s1_opening_opponents \
    tests.test_timer tests.test_stage35_docs
  ```
