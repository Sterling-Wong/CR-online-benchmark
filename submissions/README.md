# 参赛作品投稿区

每份作品使用独立目录 `submissions/<s1或s2>/<GitHub登录名>__<作品标识>/`，一个 PR 仅允许修改这一份作品目录。

- **快速初始化（推荐）**：在仓库根目录运行 `python workspace/scaffold.py <s1|s2> <code|model> <GitHub登录名>__<作品标识>` 自动生成合规目录、模板与 `meta.json`（S2 同步附带示例 `deck.json`）。
- **四份示范包**：见 [submissions/_example/](_example/)（涵盖 S1 C++/ONNX、S2 单套绝活与五套决斗）。
- **完整流程与规则**：开发、本地体检与 PR 投稿步骤见 [社区参赛指南](../AGENT_PROMPT.md)；正式预算、包体上限与评分见 [RULES.md](../docs/reference/RULES.md)；来源声明、许可与运营规则见 [GOVERNANCE.md](../docs/community/GOVERNANCE.md)。
- **可选说明**：包根目录可附 ≤ 64 KiB 的 UTF-8 `NOTES.md`，其内容与 `meta.json` 会公开展示在作品档案页。
