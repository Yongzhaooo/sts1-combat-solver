# 四职业战斗支持：范围与分工

Last confirmed: 2026-11-07，第 2 节基于 `main`（60f0943）的静态阅读；第 1 节的牌数以覆盖清单为准，其余盘点未逐项复核。
2026-12-07 起四个职业都开放战斗支持：故障机器人自 v0.9.8，静默猎手和观者自 #183（各 71/71 张奖励牌，专属遗物齐全，按下面第 4 节的验收开关）；局外全自动仍只给战士。后续顺序与验收集见 [architecture.md](architecture.md)。产品目标见 [product.md](product.md)。
2026-11-13：§2.2 与 §4 按 `main`（2575bb2）复核，补上观者姿态、真言与保留位的边界说明。

本文回答三件事：把战斗求解从铁甲战士扩到静默猎手、故障机器人、观者，原生模拟器现在缺多少；模拟器之外哪些地方写死了铁甲战士；外部协作者怎样安全地认领一块。不含任何实现。

路径缩写：`ES/` = `candidates/sts-ironclad-agent/combat_engine/combat4r/engine-source/`，`AG/` = `candidates/sts-ironclad-agent/`。

## 当前出牌分发与验证

2026-12-12 共享内核改动。战斗顺序、费用和队列在 `BattleContext::useCard` 中统一处理。`ES/src/combat/characters/CharacterCards.cpp` 根据牌本身分发。战士、猎手、机器人和观者分别维护 `IroncladCards.cpp`、`SilentCards.cpp`、`DefectCards.cpp` 和 `Watcher*.cpp`。通用打击、防御和无色牌由 `SharedCards.cpp` 维护。小刀、奇迹等衍生牌归产生它们的职业。尖啸、幽魂形态和跳过回合的 Vault 已归回对应模块，构建脚本不再注入尖啸。

修改牌的效果后运行 `tools/coverage_manifest.py --check`、原生 CTest 和 `tools/check_step_replay.py`。只有一个模块能拥有同一个效果。跨职业获得的牌必须照常生效。新的职业机制通过共享状态和队列实现，保持求解器和界面接口不变。验收范围见 [架构](architecture.md)。

以下为历史盘点。文件行号、旧分发方式和当时缺失的牌仅供追溯，当前支持范围以生成清单为准。

## 1. 模拟器盘点

### 1.1 总体

模拟器内核来自 sts_lightspeed。它的枚举和静态表已经覆盖四个职业，战斗逻辑几乎只实现了铁甲战士。

- 枚举与静态属性表覆盖全部 371 个 `CardId`：名称、Java 字符串 ID、颜色、稀有度、类型、基础伤害、虚无、固有、消耗、保留、目标、费用（`ES/include/constants/Cards.h`：enum 12，`cardStringIds` 422，`cardColors` 424，`cardBaseDamage` 433，`isCardEthereal` 466，`doesCardExhaust` 534，`doesCardSelfRetain` 633，`cardTargetsEnemy` 674，`getEnergyCost` 704）。表项存在，非铁甲战士的数值未逐张核对。
- 四职业的奖励牌池、起始卡组、起始遗物都已建好：`ES/include/constants/CardPools.h:72-74`（`RarityCardPool`，每职业 71 张，铁甲 72），`ES/src/game/GameContext.cpp:526-570`（`initPlayer`），`ES/include/constants/RelicPools.h:21`（起始遗物）与 27-60（四个职业的遗物池）。
- 牌的行为只写在三个 switch 里：`BattleContext::useAttackCard`（`ES/src/combat/BattleContext.cpp:972`）、`useSkillCard`（1226）、`usePowerCard`（1538）。新牌的落点就是这里加 `case`，再按需补 `Cards.h` 的属性表。

### 1.2 卡牌

当前数字以 `overlay/coverage_manifest.json` 为准（`python tools/coverage_manifest.py` 生成，CI 检查它是否过期）；下表是 2026-10-18 的快照，与清单一致。

按奖励牌池统计（脚本对 `RarityCardPool` 与三个 switch 的 `case` 取差集得到）。

| 职业 | 奖励牌池 | 已实现 | 缺失 | 起始牌 |
| --- | --- | --- | --- | --- |
| 铁甲战士 | 72 | 72 | 0 | 全部可用 |
| 静默猎手 | 71 | 71 | 0 | 全部可用 |
| 故障机器人 | 71 | 71 | 0 | 全部可用 |
| 观者 | 71 | 1 | 70 | Eruption、Vigilance 缺 |

- 静默猎手已实现 71 张（奖励牌池全部）：Wraith Form（`BattleContext.cpp:1538` 段）、Piercing Wail 和 Neutralize 之外，M1a、M1b、M1c、M1d 的牌都在 `SilentCards.cpp`（M1b 共 25 张攻击、26 张技能和 11 张能力牌；M1c 的 Concentrate、Prepared、Storm of Steel、Tools of the Trade、Well-Laid Plans 走 `CARD_SELECT` 多选路径；M1d 的 Night Terror 用 `CardSelectTask::NIGHTMARE`）。Piercing Wail 不在基础 switch 里，是 `overlay/build_native.py:89` 在构建时注入的。观者已有的是 Vault。
- 四个职业的基础 Strike 和 Defend 都已实现。静默猎手的起始牌 Survivor（M1a）和衍生牌 Shiv 不在奖励牌池里，已实现，不计入上表。
- 衍生牌尚不可打出共 8 张：Miracle、Smite、Safety、Insight、Beta、Omega、Expunger、Through Violence。Wish 的三个结果牌 Become Almighty、Fame and Fortune、Live Forever 也缺。
- 状态牌和诅咒牌（Burn、Decay、Doubt、Regret、Shame 在 `useNoTriggerCard`，`BattleContext.cpp:932`；Void 在 `ES/src/combat/CardManager.cpp:403`）与职业无关，已可用。

遇到未实现的牌时，模拟器在 `useAttackCard`、`useSkillCard`、`usePowerCard` 的 `default` 分支抛 `std::runtime_error("attempted to use unimplemented card: ...")`（`BattleContext.cpp:1216-1219`、`1529-1533`、`1630-1634`）。`sts_asserts` 在 `ES/include/sts_common.h:8` 无条件打开，所以这是常开的行为。异常经 pybind 变成 `RuntimeError`，在搜索中途冒出，后端把它当作一次求解错误上报。药水分支有同类的 `assert(false)`（`BattleContext.cpp:2447-2452`）。目前靠 Mod 和后端在战斗开始前按职业拒绝（见 2.1）来避免走到这里，模拟器自身没有"这张牌能不能算"的前置检查。

### 1.3 职业专属机制

| 机制 | 现状 | 位置 |
| --- | --- | --- |
| 中毒（静默） | 已有：敌人 `POISON` 状态、结算动作、Noxious Fumes、Envenom、Specimen 转移 | `ES/src/combat/Actions.cpp:944-961`，`Player.cpp:800`，`Monster.cpp:349`、`376` |
| 小刀 Shiv（静默） | 能生成（Infinite Blades、Ninja Scroll），M1a 起可打出，M1b 起 Accuracy 的加成也已实现 | `Player.cpp:705`，`BattleContext.cpp:396`；`Cards.h` 有 `SHIV` |
| 弃牌钩子（静默） | 只有手动弃牌时 Tactician、Reflex 的触发和本回合弃牌计数 | `BattleContext.cpp:2861`，`Player.h:102` |
| 弃牌选择（静默） | 单张已有：Survivor 用 `CardSelectTask::DISCARD_ONE`；多张已在 M1c 加入：`CardSelectTask::DISCARD_MANY`（恰好 N 张）和 `RETAIN_MANY`（至多 N 张，可为零），与 Gamble、Exhaust 同走 `MULTI_CARD_SELECT` 的下标集合；Tools of the Trade 在回合开始弃牌，Well-Laid Plans 在回合结束保留（`PS::RETAIN_CARDS`） | `ES/include/combat/InputState.h:21`，`Player.cpp:804-806` |
| Accuracy | 状态在枚举里，注释 `todo implement` | `PlayerStatusEffects.h:58` |
| 宝珠（机器人） | 已有：`OrbState` 数组（类型、黑暗累计）、channel（满栏先激发最旧）、栏位增减、四种宝珠的被动与激发、集中可正可负 | `Player.h`、`Player.cpp` |
| 宝珠相关动作 | `ChannelOrb`、`EvokeOrbAction`、`IncreaseOrbSlots`、`EssenceOfDarkness`、`TriggerStartOfTurnOrbsAction`、`TriggerEndOfTurnOrbsAction`、`ImpulseAction`、`DarkImpulseAction` 均已实现 | `Actions.cpp` |
| 回合开始宝珠、Loop | 已接入：等离子在回合开始给能量；Loop 每层触发最旧珠的完整被动 | `BattleContext.cpp`、`Player.cpp` |
| 集中 Focus | 已有字段和状态，可加减 | `Player.h:59`、`217`、`353` |
| 姿态（观者） | `stance` 字段和 `changeStance<S>()` 只赋值；`Actions::ChangeStance` 返回空 `Action`，所有经动作切换姿态的路径都是空操作 | `Player.h:49`、`521-523`，`Actions.cpp:134-136` |
| 姿态的伤害效果 | 已有：怒（Wrath）出伤乘 2、受伤乘 2，神（Divinity）出伤乘 3 且回合开始退出 | `BattleContext.cpp:2784-2790`、`2179-2182`，`Monster.cpp:636` |
| 姿态的其余效果 | 已有：`Actions::ChangeStance` 按 `ChangeStanceAction` 的顺序执行（先 Mental Fortress、Rushdown，再紫莲花，再平静退出 +2、神圣进入 +3，最后弃牌堆的 Flurry of Blows 触发）；回合末姿态钩子在 Java 中为空；Stance Potion 的选择仍未做 | `Actions.cpp`，`WatcherCards.cpp`（`watcherOnStanceChanged`） |
| 真言 Mantra | 能累加，未到 10 转神；Devotion 同 | `Player.cpp:602-603`、`792`，`BattleContext.cpp:283` |
| 预见 Scry | 已有：`CardSelectTask::SCRY` 走多选路径，选择掩码的第 i 位是抽牌堆从顶数第 i 张；金色之眼 +2、Melange、Foresight、Nirvana 和 Weave 的触发钩子都已接入；搜索枚举每个子集；实机经 GRID 界面的 choose/confirm 执行，从预见界面中途重新开始求解不支持 | `BattleContext::scry`，`Action.cpp`，`live_search.py` |
| 保留 | 已有：自带保留、单次保留位、回合末保留流程 | `Cards.h:633`，`BattleContext.cpp:2489-2515`；Establishment 缺（`Player.cpp:478-479`） |
| 姿态药水 | `CHOOSE_STANCE_ACTION` 状态无处理，搜索也不枚举它 | `BattleContext.cpp:2430-2431` |

缺少状态定义的 power 至少有 8 个：Storm、Heatsinks、Self Repair、Machine Learning、Mental Fortress、Rushdown、Study、Nirvana（Nightmare 已在 M1d 追加为 `PS::NIGHTMARE`，所选牌存在 `Player::nightmareCard*`）。玩家状态位掩码已扩到 128 位，`Player.h` 的 `static_assert` 在枚举超出容量时编译失败；新状态只追加在 `STATUS_COUNT` 之前，不重排。`PlayerStatusAmounts` 本身有 256 个槽，不是瓶颈。

搜索层只枚举 `PLAYER_NORMAL` 和 `CARD_SELECT` 两种输入状态，其余走 "invalid input state"（`ES/src/sim/search/BattleScumSearcher2.cpp:384-399`）。新增的姿态选择、预见都要加进枚举和 `Action.cpp`；多张弃牌与保留（M1c）已作为 `CardSelectTask` 走这条路径。已有的 `CardSelectTask`（`ES/include/combat/CardSelectInfo.h:14-35`）里有 Hologram、Seek、Recycle、Meditate、Setup、Secret Technique 等名字，但对应牌没有实现，选择处理函数只有部分存在（`BattleContext.cpp:2985-3190`）。

### 1.4 遗物

遗物池按职业区分已经正确（`RelicPools.h`）：通用池每职业相同，职业专属遗物各 9 到 11 个。

| 职业 | 专属遗物（含起始） | 已有钩子 | 无钩子或依赖空实现 |
| --- | --- | --- | --- |
| 静默猎手 | 11 | Ring of the Snake、Ring of the Serpent、Ninja Scroll、Twisted Funnel、Wrist Blade、Paper Krane、The Specimen、Snecko Skull、Tingsha、Tough Bandages、Hovering Kite（M1d，钩子在 `BattleContext::onManualDiscard`） | 无 |
| 故障机器人 | 9 | Cracked Core、Frozen Core、Data Disk、Runic Capacitor、Symbiotic Virus、Nuclear Battery、Inserter、Gold-Plated Cables、Emotion Chip | 无 |
| 观者 | 9 | Pure Water、Holy Water（依赖不可打出的 Miracle）、Damaru、Teardrop Locket（依赖空的姿态切换）、Cloak Clasp、Duality | Golden Eye、Violet Lotus、Melange 已有钩子和测试（`watcher_relics_test`） |

钩子位置：`BattleContext.cpp:81-83`、`116-132`、`190-193`、`274-367`、`392-454`、`1881`、`2053-2060`、`2759`，`Monster.cpp:349`、`621`，`Player.cpp:369`、`601-634`。

### 1.5 药水

职业药水大多有分支：Focus Potion（`BattleContext.cpp:2367`）、Bottled Miracle（2291）、Stance Potion、Ambrosia、Essence of Darkness、Liquid Memories 等。其中 Stance Potion 和 Ambrosia 仍依赖观者姿态机制；Essence of Darkness 已随 M3 宝珠系统实现。

### 1.6 规模判断

三个职业的缺牌数相当（69、71、70），差别在共享机制的欠债：

- 静默猎手：几乎不需要新子系统。中毒已有，Shiv 打出和 Accuracy 已有，多张弃牌与保留选择在 M1c 复用 `CARD_SELECT` 多选路径。
- 观者：需要姿态状态机（补齐 `ChangeStance`、平静退出、真言转神）、预见（新输入状态加搜索枚举）、Wish 和 Alpha 链，约是中等规模。
- 故障机器人：宝珠系统（数组、channel 与 evoke、被动、集中、回合触发、闪电随机目标与 Java 的随机数消耗次序一致）、全部机器人牌与职业遗物已在 M3 落地，剩余的是真值校准与职业开关。

## 2. 模拟器之外的铁甲战士假设

### 2.1 开关：三处列表加一致性检查

- 战斗支持：`overlay/backend.py` 的 `SUPPORTED_CLASSES` 与 `SolverMod.java` 的 `SUPPORTED`，现为战士、机器人、静默猎手和观者（局外 `OutsidePacket` 仍只支持战士）。`tools/check_character_registry.py`（CI 运行）断言两者相等。面板文案 `SolverMod.supportedNames()` 是手写的，不在检查里，开开关时一并改。
- 局外全自动：`OutsidePacket.java` 的 `build` 与 `plannedRoute` 只接受战士，机器人走战斗全自动。检查只要求它是战斗支持的子集。局外网络、路线偏好和删牌顺序按战士数据训练和书写（`Distill2.java` 的别名表、`OutsidePacket.java` 的 Strike/Defend/Bash 删牌顺序），新职业没有现成模型，所以战斗支持和局外全自动分开开放。

### 2.2 状态捕获、导入与核对

- 导入器读快照里的 `character`（`ES/bindings/slaythespire.cpp` 的职业映射），缺省时按战士处理，以兼容旧导出。
- 机器人的宝珠、栏位和 Focus 已进入导出、快照、导入和逐步核对，但这些字段是分散加在约 8 个文件里的，没有共用的字段表。新职业的状态字段按[架构](architecture.md)的角色状态字段契约加入：Mod 导出、快照导入和逐步核对在同一个 PR 里改，由检查保证三处都到位。
- 观者的姿态、真言和保留位已进快照与核对：导入器能读可选的 `stance`/`mantra`，牌条目可带 `retain`；`build_snapshot` 在捕捉有这三项时原样写进快照（没有就不写，导入器缺省中立、无真言、不保留，导出端不编值），`compare_battle` 逐项比对，观测没记录的字段记 `missing_observation` 而不是算作一致。代码里的姿态拼写只有引擎的 `stanceNames[]` 一张表（暴露为 `sts.STANCE_NAMES`），检查脚本从它解包，不另写一份。Mod 侧现在导出这三项：`CombatStatePatch` 在玩家条目里写 `stance`（游戏的姿态 id）和 `mantra`（Mantra 能力的层数，没有则为 0），`CardExportPatch` 在每张牌上写 `retain`（一次性保留位，来自 Well-Laid Plans、Meditate、Equilibrium；自带保留的牌由引擎按牌本身判断，不进这一位）。读取逻辑在 `steamstateexport/WatcherExport.java`，只依赖游戏类，所以无头 Java 真值也能直接调用。姿态与真言已是 `CHARACTER_FIELDS` 的两行（角色 WATCHER）；保留位是卡级字段，那张表只扫玩家级键，所以 `tools/check_character_fields.py` 在表之外单独验证它的导出、导入和逐步比对。真实导出记录是 `overlay/test/watcher-state-export.json`，由无头 Java 真值跑一局观者战斗取得（打出 Defend、Prostrate、Eruption，再执行 Meditate 的选牌动作而不触发其回合结束），记录里姿态为 Wrath、真言为 2、被 Meditate 取回的牌带保留位。它是 `CombatStatePatch` 与 `CardExportPatch` 输出的投影，还没有从在线 Steam 游戏里录过一份。
- 牌池导出与职业无关，换职业不用改；Java 卡牌 ID 与引擎名不一致的牌由覆盖清单的映射表处理。

### 2.3 搜索评估与启发式

- 终局评估以血量为主，不依赖职业（`ES/src/sim/search/BattleScumSearcher2.cpp:625-642`、`686-696`），可复用。未结束的节点只看怪物血量比例，所以姿态、宝珠、Focus 等铺垫价值不会被计入，影响搜索质量，不影响正确性。
- 出牌顺序先验按牌写死，覆盖铁甲牌和少数通用牌（`ES/src/sim/search/ExpertKnowledge.cpp:9` 起，被 `BattleScumSearcher2.cpp:338` 使用）。新职业的牌默认没有先验，可以先留空，之后按需要补。
- `overlay/native.cpp:71-76` 的"战斗价值折算"常数（能量、Pen Nib 等）是手设值。
- 战后恢复：`ES/include/combat/VictoryHp.h:28-44` 只含 Burning Blood、Black Blood、Face of Cleric 等，对其他职业不缺项；`overlay/recovery.py` 与职业无关。
- 起始遗物触发和起始卡组是 `GameContext` 层的东西，产品只在战斗中使用模拟器，局外选择来自实时游戏，所以这一层不必为产品完工。

### 2.4 局外规则、路线与蒸馏模型

- 路线规划 `RoutePlanner.java` 不读职业，只是被 `OutsidePacket.java:139` 挡住。
- 局外网络 Distill2 的特征词表覆盖模拟器全部 371 张牌（`overlay/resources/sts1solver/distill2-schema.json`），但权重来自铁甲数据（README 说明为早期训练结果）。换职业没有现成模型。`Distill2.java:104-124` 对未知 ID 直接抛错。
- 写死铁甲内容的规则：删牌和变牌只允许诅咒、Strike、Defend、Bash（`OutsidePacket.java:471-472`、`856-857`，`EventRules.java:55-56`）；遗物评分是"铁甲自动驾驶的草稿阈值"（`RelicScore.java:10`、`37-41`、`71-88`）；规则校对单整体面向铁甲（`docs/outside-rules.md:1`）。
- 提议：局外自动驾驶保持铁甲专属，不与战斗支持绑定。这与 architecture.md 的路线第 2 项一致，把"战斗支持"和"自动驾驶支持"分成两个独立的发布声明。

### 2.5 包装与文案

- 构建和打包只引用 `candidates/sts-ironclad-agent` 路径，是目录名，不涉及职业逻辑（`tools/build_solver_runtime.py:13`、`package_*_runtime.py`）。
- `tools/check_solver_runtime.py:21` 用 `CharacterClass.IRONCLAD` 做冒烟检查。
- 面向用户的文案写着铁甲：`WORKSHOP_DESCRIPTION.md:1-3`、`README.md` 的"What it does"和"Full autopilot"、`overlay/resources/localization/*.tsv` 的"战士"。README 的支持范围表述只在某职业发布时才改。

## 3. 里程碑顺序（proposed）

原则：每一步合并后产品照常可用，没有完成的职业继续报告"战斗引擎目前支持…"，不改变铁甲行为。

**M0 打地基（已完成）。** 职业开关一致性检查、覆盖清单与求解前拒绝、按职业分发（`ES/src/combat/characters/`）、状态位扩容、快照可选字段与导入器读职业、校准运行器、四职业首批校准用例和无头引擎参考适配器均已落地（见 [真值校准与夹具](truth-calibration.md)）。以下是 M0 原计划，留作对照。
- 把"支持的职业"集中成一份清单，加测试断言 2.1 的三处一致。
- 加覆盖清单工具：从 `RarityCardPool`、三个 switch、遗物钩子生成"已实现和未实现"表，并加一个检查：声明支持的职业必须没有未实现的奖励牌、起始牌、衍生牌、专属遗物。
- 把"未实现的牌"从常开的运行时异常，改为后端在求解前的明确拒绝（报告限制而不是求解错误）。
- 补卡牌和遗物 ID 的映射表与测试（`Strike_G/B/P`、`Defend_G/B/P` 及 Java 与枚举名不一致的牌）。
- 快照格式预留可选字段 orbs、stance、retain，生产端和消费端同版本改动（architecture.md 的兼容性要求）。
- 扩容玩家状态位掩码，给"状态数不得超过容量"加编译期断言（`Player.h:279` 有被注释掉的 `static_assert`）。
- 把导入处的 `cc = IRONCLAD` 改为读快照里的职业。

**M1 静默猎手（M1a 到 M1d 已完成，自 2026-11-24 起与观者并行）。** 原计划先做；实际机器人先完成，观者由协作者先行，静默猎手并行推进。M1c 不新增输入状态，复用已有的 `CARD_SELECT` 多选路径（`MULTI_CARD_SELECT` 的下标集合），不再等观者的预见；预见走同一条路径。牌的行为对照 destire-mio/sts-silent-gpu（MIT）移植：它的 Java 实录轨迹成为原生夹具（`fixtures/native/THE_SILENT/upstream-*`，`tools/check_step_replay.py` 逐动作核对），它的引擎只作离线差分对照（`tools/truth_calibration/upstream_ledger.py` 给出每张牌的待办），不是运行时后端。静默猎手的共享机制欠债仍最小，中毒、Shiv 生成、手动弃牌钩子、Ring of the Snake 等已有，不需要新子系统，改动集中在牌的 switch 和选择任务（`DISCARD_MANY`、`RETAIN_MANY`、`NIGHTMARE`）。弃牌选择、Shiv、出牌后钩子也是后两个职业会复用的基础。
- M1a（已完成）：起始牌（Survivor、Neutralize）、Shiv、不引入新机制的牌。
- M1b（已完成）：中毒和 Shiv 系的牌，Accuracy、Envenom、Catalyst 等；Snecko Skull 唯一的效果（玩家施加的每次中毒加 1）已在共用的中毒施加路径里实现。
- M1c（已完成）：弃牌与保留的多张选择（含搜索枚举，复用 `CARD_SELECT` 多选路径）与依赖它的牌：Concentrate、Prepared、Storm of Steel、Tools of the Trade、Well-Laid Plans。
- M1d（已完成）：专属遗物 Tingsha、Tough Bandages、Hovering Kite 和 Night Terror（`PS::NIGHTMARE`，所选牌存在 `Player::nightmareCard*`）。
- M1e（已完成，#183）：验收通过，开静默猎手的支持开关。

**M2 观者（已完成，#183）。** 姿态状态机（M2a 由协作者完成，#145、#156）、全部 71 张奖励牌和 11 张衍生牌、Golden Eye 与 Violet Lotus。预见、Wish 与姿态药水的二选一、Omniscience 与 Meditate 的选择都走 `CARD_SELECT` 多选路径（`CardSelectTask::SCRY`、`CHOOSE_ONE`、`OMNISCIENCE`、`MEDITATE`）；姿态、真言、保留、最近两张牌的类型、本场获得的真言都按角色状态字段契约进入导出、快照和核对。
**M3 故障机器人（已完成）。** 宝珠子系统、Focus 联动、全部机器人牌与遗物已实现，v0.9.8 起开放战斗支持；局外全自动仍只支持战士。

需要玩家选择的牌和遗物，选择必须进入搜索枚举（加一个 `CardSelectTask`）才算实现。实现了牌、却跳过其中的选择，覆盖清单发现不了，会在实机里给出错误路线。

M2 与 M3 的先后取决于协作者兴趣；若只能选一个，观者规模小于机器人。每个里程碑的职业开关，都只在该职业的验收集通过后才打开。

## 4. 验证方式

现有检查（不需要游戏的部分在 CI 里跑，见 `.github/workflows/native-runtime.yml`，对 `candidates/**`、`overlay/**`、`tools/**` 的 PR 触发，三个操作系统、Python 3.11 和 3.14）：

- `tools/build_solver_runtime.py`：构建原生引擎，并在第 29 行运行 CTest。现有 CTest 目标见 `AG/combat_engine/CMakeLists.txt:55-68`：`thief_value`、`victory_hp`、`pen_nib`、`chaos_double_tap`。它们是"构造 `GameContext`、初始化一场战斗、断言结果"的独立程序（见 `AG/combat_engine/tests/pen_nib_test.cpp`），新职业的单牌或单机制单元测试按这个模板加。
- `tools/check_headbutt.py`、`check_armaments_identity.py`、`check_corruption_snecko.py`：用记录下来的原版游戏前后状态回放（夹具在 `overlay/test/*.json`）。这是"原版结果作为真值"的现成模式，新职业的牌按同样方式加夹具。
- `AG/sim_patch/alignment/tests/compare_cards.py`、`compare_powers.py`：用导入的原版夹具比较单个动作的结果，需要 `ALIGNMENT_BUILD` 与 `STS_AGENT_ROOT` 环境变量。
- `tools/check_backend_launcher.py`、`check_backend_protocol.py`、`check_solver_runtime.py`：后端启动、拒绝不支持状态、取消、引擎身份。开关变化时 `check_backend_protocol.py` 需要加职业用例。
- Java 侧检查（`overlay/test/*Check.java`，由 `overlay/build.py:76-100` 在本地构建时运行，需要 JDK 和游戏 JAR）：`OutsidePacketCheck` 覆盖局外门禁，改动 2.1 时要跟着改。
- 双 Mod 构建（`docs/mod-pair-ci.md`、`mod-pair.yml`）是自托管机器上的手动流程，不接受外部 PR。

按里程碑：

| 里程碑 | 检查 |
| --- | --- |
| M0 | 覆盖清单检查；一致性测试；ID 映射测试；铁甲的全部现有检查不变；`check_backend_protocol.py` 增加"其他职业被拒绝"用例 |
| M1、M2、M3 的每一小步 | 每张或每组牌一个 CTest 程序；至少一组原版夹具（见下）；该职业的 ID 映射；快照往返测试（导入后核对通过）；覆盖清单检查通过 |
| 打开某职业的开关 | 校准用例全过；在真值上用生产的 C++ 求解器跑该职业 A0、A20 各 20 局整局，每个动作后比对，0 报错、0 分歧、0 终局预测失败，全部自然终局（遇错即停，修好整组重跑）；其他职业 500 个搜索根和 50 场整局与 `main` 逐位一致。故障机器人、静默猎手和观者都按这个开的。人工在游戏里跑一遍（动画和菜单时序）在开关之后用预览版做 |

### 与 Java 真值的差分

原版 Java 真值引擎是私有的，不在本仓库里，也不提供给协作者。协作者用自己的游戏搭真值，先用维护者公开的校准用例校准，再用它生成原生夹具；格式、适配器协议和流程见 [真值校准与夹具](truth-calibration.md)。校准观测已包含宝珠和姿态；Mod 的快照导出还没有（见 2.2）。

观者校准集的 1052 个检查点由 `tools/check_calibration_parity.py` 逐个记账（`--expect-checkpoints=1052` 把分母钉住，缺一个检查点就失败）：比对了多少、观测不到多少、导不进多少，另加比对出差异的一条，这几个数必须等于检查点总数。「导不进」按成因具名——引擎还没实现的牌、非战斗观测（按 phase）、战斗已结束；报告叫不出原因的导入失败单独列一段并写出第一条错误，不混进任何一类，也不会被静默吞掉。一个检查点整体比对了、但其中一项因捕捉没记录被跳过时，那一项单列在三个数下面，不混进「比对了」。全部检查点都比不了时打 SKIP 而不是通过：这套捕捉还没走到导入边界。字段边界本身见 2.2。

只读检查结果（未运行）：私有真值引擎的命令行支持选择职业。`HeadlessCli.java:124-127` 把 `new <seed> <CLASS> <ascension>` 里的职业名解析为 `AbstractPlayer.PlayerClass`（SILENT 映射为 THE_SILENT），`GameKernel.java:127` 的 `newRun` 接受任意职业，`unlockAll` 的说明覆盖四个职业。这只证明能开局，三个职业的战斗是否与原版一致没有验证，也没有复制其中任何源码。

真值还没校准通过时，协作者仍可以做：按游戏规则写 CTest 单元测试，核对牌面数值和描述，以及检查覆盖清单。但这些不能代替差分，不应作为打开开关的依据。

## 5. 协作方式

**分支与 PR。**
- 代码和 CI 要求见 [CONTRIBUTING](../CONTRIBUTING.md)。PR 目标分支为 `main`。
- 协作者 fork，从确认的基线开一个按职业和里程碑命名的分支，一个 PR 对应一个小步（如"静默猎手 M1a"），附上覆盖清单的变化和新增的检查。
- 不要用 `pull_request_target`，`docs/mod-pair-ci.md` 已说明原因。

**所有权划分。** 冲突集中在几处共享文件，建议按下表分工，共享文件的改动尽量小，并由 M0 先落地结构。

| 区域 | 说明 | 建议 |
| --- | --- | --- |
| `Cards.h` 的属性表 | 每个数组是单行长表，按枚举顺序，改动极易冲突 | 只改自己职业的牌的数值，不重排枚举；考虑 M0 先把表拆成按职业的文件或每牌一行 |
| 三个 `use*Card` switch | 同一函数里多人加 `case` | M0 把每个职业的 `case` 拆到各自的函数或文件，如 `useSilentCard`，再由主 switch 分发 |
| `PlayerStatusEffects.h` 的状态枚举与位掩码 | 追加会改变数值，且有 96 位上限 | 由维护者或 M0 统一追加，协作者不自行插入 |
| `Player.cpp` 的回合钩子 | 多个职业改同一个 switch | 每次小改动前先同步基线 |
| 搜索枚举 `BattleScumSearcher2.cpp`、`Action.cpp` | 新输入状态（预见、姿态选择；弃牌选择已在 M1c 加入） | 状态由先到的职业添加，后来者复用 |
| `backend.py`、`SolverMod.java`、`OutsidePacket.java` 的开关 | 三处同步 | 只在打开开关的 PR 里改，由维护者合并 |

一人一职业最稳妥；预见这类跨职业复用的基础件（弃牌选择已由 M1c 加入），放在首个用到它的职业的 PR 里，其他职业等它合并后再用。`Player.cpp`、`Actions.cpp` 暂不拆分，冲突靠认领和小 PR 控制。

**协作者需要在本地准备。**
- 自己的《杀戮尖塔》正版副本（仓库不含游戏 JAR、字体、资源或 Java 源码，见 `THIRD_PARTY_NOTICES.md`）。
- ModTheSpire 和 BaseMod（README 要求另行安装）。
- JDK 9+、Python 3.11+、CMake 3.19+、C++17 编译器、`pybind11==3.1.0`（见 README 的原生源码构建）。
- 原生部分（CTest、覆盖清单、ID 映射、快照往返）不需要游戏；Java 检查和实机验证需要游戏、MTS 和 BaseMod。
- 若要生成夹具，还需要一个通过校准的真值引擎（见 [真值校准与夹具](truth-calibration.md)），没有的话只能做到单元测试这一层。

## 6. 未确定项

- 各职业缺牌数是按"三个 switch 的 `case` 与牌池的差集"得到的静态结果，没有编译或运行验证；非铁甲牌的 `Cards.h` 数值未核对。
- Java 卡牌 ID 与枚举名的不一致清单需要对照实际游戏导出确认，本文只给出已知的几例。
- 搜索对新职业的预算和启发式是否够用，需要有可玩的实现后才能评估。
