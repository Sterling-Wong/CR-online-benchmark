# CRForge 裁判

裁判使用 Java 21、Git 和 Python 3.12。构建需要访问上游 GitHub、Gradle 与 Maven 资源。上游提交、桥接补丁、游戏数据版本、内容 SHA 和数据表 SHA-256 树摘要由 `assets.lock.json` 锁定。构建目录里的 `build.json` 记录实际使用的 JAR 与 Python 桥接文件摘要。

## 获取并验证运行资产

在项目根目录运行以下命令。Gradle 从游戏资源 CDN 读取 `16.635.8` 需要的文件，根据上游指纹核验源文件，再在本地生成数据表。

```bash
python3.12 -m venv .venv
source .venv/bin/activate
python -m pip install -r engine/requirements.txt
python -m engine.build --assets cdn
python -m unittest discover -s tests -p test_engine_crforge.py -v
```

已有 CDN 布局的素材目录时，将 `--assets cdn` 改为 `--assets file:///absolute/path/to/cdn/`。该目录包含 `062a11e0500c03cc041f123413b1ef1846b539a4/fingerprint.json` 及其列出的资源文件。已有同版本生成表的操作者可传 `--tables /absolute/path/to/tables/16.635.8`，同样会校验表文件的摘要。构建支持 `--source` 指定本地上游 Git checkout 供离线开发。

默认输出为 `.runtime/crforge`。可以用 `--output` 选择全新目录，并用 `CR_ARENA_CRFORGE_RUNTIME` 指定裁判加载该目录。资产和构建结果通过此入口在本机恢复。上游文档记录了素材目录格式和查验方式。[CRForge game tables](https://github.com/voonhous/crforge/blob/81c05ce30c02180c3a03234ce6f77a3ea40e15cd/docs/game-tables.md)

## S1 试跑参数

`seasons/s1-preview/decks.json` 写入固定 24 套主流牌池、种子和本阶段对局参数。预览采用排位时间线，卡等上限和国王等级为 16，两席都用塔公主。每 5 tick 决策一次，起步固定上限为 12000 tick，引擎报告自然终局。每个牌组的 `sp` 是八张牌的原生卡牌 ID、相对等级、可选形态，`sc` 是塔兵选择。牌组顺序由配置固定。试跑参数由赛季配置提供，裁判只加载配置中的排位模式。

裁判以 CRForge 席位缓冲区构造 MoonlightCR 的 `PublicSeatView`，用同一个 `observation.v1` 为两席投影公开协议。每步先检查两席提交是否合法，再共同推进游戏。入队与实际执行分别记录在回执里。由于引擎存在出牌延时，某次 `step()` 返回的 `queued` 动作可能在后续 tick 落地，终局 `command_attempts` 保留动作的最终状态。

回归用例核对正式 24 套 S1 牌组的双席开局、双方塔兵与觉醒声明，并对照固定种子下两次出牌、一次技能的回执、前 450 tick 的公开观测摘要和自然终局。可用同一命令在评测机执行，核对同一份基准文件。

旧版 Top 20 牌池曾做过逐卡试跑。固定种子 `160635801`，将 p01–p10 与 p20–p11 反向配对，控制两席优先出尚未覆盖的牌。10 局均自然结束，20 套里的 160 个卡槽均有成功执行记录。三个未轮转到觉醒的卡槽分别用针对性局面补验，p08 与 p13 的皇家野猪、p16 的特斯拉均实际以觉醒形态出牌。技能检查覆盖直接部署的英雄和通过投射物生成的英雄。回归包含后一种情况下对己方技能可见性和执行回执的检查。

S2 的 186 种形态部署、公开塔兵与回放检查由 `python -B -m unittest tests.test_s2_runtime -v` 执行。静态卡表可用 `python -m engine.export_cards` 从同一份已校验的运行时重新生成。
