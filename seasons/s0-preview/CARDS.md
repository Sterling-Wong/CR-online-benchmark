# S0 卡牌速查

列出 S0 预览牌池 p01–p20 中的 79 张可出牌卡和 1 种塔兵。名称采用 CRForge 16.635.8 的数据表键，括号补充常用英文名。费用为基础圣水费用，决策时读取当前槽位的 `effective_cost`。牌池中的觉醒和英雄形态由各套牌的 `el` 配置决定。技能仅在本席的 `ability_sources` 和 `ability_runtime_states` 对应时可提交。

| card_id | 名称 | 费用 | 类型 | S0 觉醒 | 主动技能（圣水） |
| --- | --- | ---: | --- | --- | --- |
| 26000000 | `Knight` | 3 | 兵种 | 有 | 英雄形态 `Knight_hero_Ability`（2） |
| 26000001 | `Archer` (Archers) | 3 | 兵种 | 有 | — |
| 26000003 | `Giant` | 5 | 兵种 | — | — |
| 26000006 | `Balloon` | 5 | 兵种 | — | — |
| 26000007 | `Witch` | 5 | 兵种 | 有 | — |
| 26000008 | `Barbarians` | 5 | 兵种 | — | — |
| 26000009 | `Golem` | 8 | 兵种 | — | — |
| 26000010 | `Skeletons` | 1 | 兵种 | 有 | — |
| 26000011 | `Valkyrie` | 4 | 兵种 | — | 英雄形态 `ValkyrieHero_Ability`（3） |
| 26000012 | `SkeletonArmy` | 3 | 兵种 | 有 | — |
| 26000013 | `Bomber` | 2 | 兵种 | — | — |
| 26000014 | `Musketeer` | 4 | 兵种 | — | 英雄形态 `Musketeer_hero_Ability`（3） |
| 26000015 | `BabyDragon` | 4 | 兵种 | 有 | — |
| 26000018 | `MiniPekka` | 4 | 兵种 | — | 英雄形态 `MiniPekkHeroAbility`（1） |
| 26000020 | `GiantSkeleton` | 6 | 兵种 | — | — |
| 26000021 | `HogRider` | 4 | 兵种 | — | — |
| 26000023 | `IceWizard` | 3 | 兵种 | — | 英雄形态 `IceWizardHero_ability`（2） |
| 26000024 | `RoyalGiant` | 6 | 兵种 | 有 | — |
| 26000025 | `SkeletonWarriors` (Guards) | 3 | 兵种 | — | — |
| 26000026 | `Princess` | 3 | 兵种 | — | — |
| 26000029 | `LavaHound` | 7 | 兵种 | — | — |
| 26000030 | `IceSpirits` | 1 | 兵种 | — | — |
| 26000031 | `FireSpirits` | 1 | 兵种 | — | — |
| 26000034 | `Bowler` | 5 | 兵种 | — | 英雄形态 `BowlerHeroAbility`（2） |
| 26000035 | `RageBarbarian` (Lumberjack) | 4 | 兵种 | 有 | — |
| 26000036 | `BattleRam` | 4 | 兵种 | 有 | — |
| 26000038 | `IceGolemite` (Ice Golem) | 2 | 兵种 | — | — |
| 26000039 | `MegaMinion` | 3 | 兵种 | — | 英雄形态 `MegaMinion_Teleport_Ability`（2） |
| 26000040 | `BlowdartGoblin` (Dart Goblin) | 3 | 兵种 | — | — |
| 26000041 | `GoblinGang` | 3 | 兵种 | — | — |
| 26000042 | `ElectroWizard` | 4 | 兵种 | — | 英雄形态 `ElectroWizardHero_Ability`（2） |
| 26000043 | `AngryBarbarians` (Elite Barbarians) | 6 | 兵种 | 有 | — |
| 26000044 | `Hunter` | 4 | 兵种 | — | — |
| 26000046 | `Assassin` (Bandit) | 3 | 兵种 | — | — |
| 26000048 | `DarkWitch` (Night Witch) | 4 | 兵种 | — | — |
| 26000049 | `Bats` | 2 | 兵种 | 有 | — |
| 26000050 | `Ghost` (Royal Ghost) | 3 | 兵种 | 有 | — |
| 26000052 | `MiniSparkys` (Zappies) | 4 | 兵种 | — | — |
| 26000053 | `Rascals` | 5 | 兵种 | — | — |
| 26000054 | `MovingCannon` (Cannon Cart) | 5 | 兵种 | — | — |
| 26000056 | `SkeletonBalloon` | 3 | 兵种 | 有 | — |
| 26000058 | `Wallbreakers` | 2 | 兵种 | — | — |
| 26000059 | `RoyalHogs` | 5 | 兵种 | 有 | — |
| 26000061 | `Fisherman` | 3 | 兵种 | — | — |
| 26000063 | `ElectroDragon` | 5 | 兵种 | 有 | — |
| 26000064 | `Firecracker` | 3 | 兵种 | 有 | — |
| 26000065 | `MightyMiner` | 4 | 兵种 | — | `MightyMinerLaneSwitch`（1） |
| 26000072 | `ArcherQueen` | 5 | 兵种 | — | `ArcherQueenRapid`（1） |
| 26000080 | `SkeletonDragons` | 4 | 兵种 | — | — |
| 26000084 | `ElectroSpirit` | 1 | 兵种 | — | — |
| 26000085 | `ElectroGiant` | 7 | 兵种 | 有 | — |
| 26000087 | `Phoenix` | 4 | 兵种 | — | — |
| 26000095 | `GoblinDemolisher` | 4 | 兵种 | — | — |
| 26000102 | `Berserker` | 2 | 兵种 | — | 英雄形态 `BerserkerHeroAbility`（3） |
| 26000107 | `MinionGiant` | 4 | 兵种 | — | — |
| 27000000 | `Cannon` | 3 | 建筑 | 有 | — |
| 27000001 | `GoblinHut` | 4 | 建筑 | — | — |
| 27000002 | `Mortar` | 4 | 建筑 | 有 | — |
| 27000003 | `InfernoTower` | 5 | 建筑 | — | — |
| 27000006 | `Tesla` | 4 | 建筑 | 有 | — |
| 27000007 | `Elixir Collector` | 6 | 建筑 | — | — |
| 27000008 | `Xbow` (X-Bow) | 6 | 建筑 | — | — |
| 27000009 | `Tombstone` | 3 | 建筑 | — | — |
| 27000010 | `FirespiritHut` (Furnace) | 4 | 兵种 | 有 | — |
| 27000013 | `GoblinDrill` | 4 | 建筑 | 有 | — |
| 28000000 | `Fireball` | 4 | 法术 | — | — |
| 28000001 | `Arrows` | 3 | 法术 | — | — |
| 28000004 | `GoblinBarrel` | 3 | 法术 | 有 | — |
| 28000007 | `Lightning` | 6 | 法术 | — | — |
| 28000008 | `Zap` | 2 | 法术 | 有 | — |
| 28000009 | `Poison` | 4 | 法术 | — | — |
| 28000010 | `Graveyard` | 5 | 法术 | — | — |
| 28000011 | `Log` (The Log) | 2 | 法术 | — | — |
| 28000012 | `Tornado` | 3 | 法术 | — | — |
| 28000014 | `Earthquake` | 3 | 法术 | — | — |
| 28000015 | `BarbLog` (Barbarian Barrel) | 2 | 法术 | — | 英雄形态 `BarbLogHeroAbility`（1） |
| 28000016 | `Heal` (Heal Spirit) | 1 | 兵种 | — | — |
| 28000017 | `Snowball` (Giant Snowball) | 2 | 法术 | 有 | — |
| 28000018 | `RoyalDelivery` | 3 | 法术 | — | — |

塔兵 `159000000` 对应 `King_PrincessTowers`（塔楼公主），在公主塔的 `tower_troop_id` 中出现。塔兵没有出牌费用。

具体牌组与配置见 [decks.json](decks.json)。
