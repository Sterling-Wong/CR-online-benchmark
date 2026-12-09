# S2 自组牌试跑

在投稿包的根目录放入 `deck.json` 即报名 S2。复制 [示例牌组](example-deck.json)，从 [赛季牌池](rules.json) 的 `cards` 中选择八个键，按希望提交的顺序排列。`tower` 使用塔兵 ID。可用牌型和等级取自当前 S0 的 20 套牌组，锁在 S2 配置中。此版用于验证组牌与回执，正式赛制和排名另行公布。

本版允许八张基础 ID 各异的卡，同一张卡的普通、觉醒或英雄形态占同一个名额。每套最多两张觉醒和一张英雄，使用 ID 为 159000000 的塔兵。裁判从赛季配置填写等级和形态。选手只提交牌型键、顺序和塔兵。相同牌组内容的 JSON 排版变化保留同一牌组版本。

```bash
mkdir -p submissions/alice__deckbot
cp workspace/cpp/template.cpp submissions/alice__deckbot/bot.cpp
cp bots/cpp_baseline/meta.json submissions/alice__deckbot/meta.json
cp seasons/s2-deckbuild/example-deck.json submissions/alice__deckbot/deck.json
python workspace/check.py submissions/alice__deckbot --author alice --smoke
```

把 alice 换为自己的 GitHub 登录名，并按实际作品填写 `meta.json`。模型赛道从 [ONNX 模板](../../workspace/templates/onnx/) 起步，再添加同样的 `deck.json`。本地双席均可自组牌，陪练使用该席指定的固定牌组。提交时凭 `deck.json` 选择 S2，凭 `meta.json` 中的 `track` 选择赛道。两季沿用相同的 CRForge 资源、种子与各赛道陪练和预算。在线 PR 预检与本地体检调用同一组校验。

S2 回执的 `spec.deck_ids` 显示自组牌标识或预置牌组编号。`spec.decks` 记录各席实际交给引擎的卡、塔兵、等级和形态。`spec.deck_versions` 记录两组数据各自的 SHA-256。更新卡牌、形态或顺序会产生新牌组版本和场次 ID。
