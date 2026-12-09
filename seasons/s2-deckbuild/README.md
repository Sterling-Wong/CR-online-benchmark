# S2 决斗榜组牌说明

在投稿包根目录放入一份 [deck.json](example-deck.json) 或 [decks.json](example-decks.json) 即报名 S2，两份示例都可直接通过组牌校验。S2 沿用 S1 的 16 级排位设置、CRForge 16.635.8 和公开观测协议。

## 选牌与阵容

- 从 [rules.json](rules.json) 的 cards 字典选择八个基础 ID 各异的牌型。普通形态使用基础键，真实支持的觉醒与英雄形态分别带 -ev1 和 -hero 后缀。卡牌属性和技能见 [cards_stats.json](cards_stats.json)。
- 觉醒占觉醒槽或通配槽，英雄和冠军占英雄槽或通配槽。每套最多两张觉醒或两张英雄／冠军，特殊牌合计最多三张。每张牌只能选一种形态。
- 每套选择一个塔兵。159000000 为公主塔，159000001 为炮手，159000002 为匕首公爵夫人，159000004 为皇家厨师。
- 单套绝活提交 deck.json（cr.deck.v1）。比赛将这一套复制到五个阵容位置。
- 五套决斗阵容提交 decks.json（cr.lineup.v1）。decks 数组含五个 deck 对象。基础 ID 跨套互不重复时标为「全能 40 卡」。也可通过 signature_card 指定唯一的招牌基础键，让它出现在两至五套牌中，其余牌跨套互不重复。塔兵可跨套重复。

裁判将每套牌的主卡按基础 ID 升序排列，JSON 中的主卡顺序不会影响牌组版本或洗牌。阵容数组的顺序用于标识五个阵容位置。

[CRForge 原生控制器](https://github.com/voonhous/crforge/blob/81c05ce30c02180c3a03234ce6f77a3ea40e15cd/core/src/main/java/org/crforge/core/battle/unit/Standard1v1Battle.java) · [排位特殊槽位规则](https://supercell.com/en/games/clashroyale/blog/news/mid-march-update/)

## 本地试战

    mkdir -p submissions/s2/alice__deckbot
    cp workspace/cpp/template.cpp submissions/s2/alice__deckbot/bot.cpp
    cp submissions/_example/s1/code/meta.json submissions/s2/alice__deckbot/meta.json
    cp seasons/s2-deckbuild/example-decks.json submissions/s2/alice__deckbot/decks.json
    python workspace/check.py submissions/s2/alice__deckbot --author alice --smoke
    python workspace/challenge.py submissions/s2/alice__deckbot --fast --workers 2

将 alice 换成自己的 GitHub 登录名，并按实际作品填写 meta.json。模型赛道使用 [ONNX 模板](../../workspace/templates/onnx/)。用 workspace/play.py 的 --deck-a 和 --deck-b 可为提交阵容的席位选择 0 至 4 号牌组。普通参赛者每赛道保留一个 S2 作品，同一投稿目录提交新版时替换该赛道的在榜版本。

回执的 spec.deck_ids 显示自组牌标识或固定牌组编号，spec.decks 保留各席卡组和塔兵，spec.deck_versions 保留各席牌组摘要。完整赛程回执同时保存换边前后的阵容位置。
