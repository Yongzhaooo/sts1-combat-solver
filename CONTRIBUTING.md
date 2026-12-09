# 参与开发 / Contributing

四个职业的战斗求解都已支持：战士、故障机器人、静默猎手和观者。局外全自动（选路、选牌、商店、事件）目前只给战士。欢迎修偏离、补测试、改面板，以及把局外全自动扩到其他职业。联系邮箱：yongzhao.derek@gmail.com。

Combat solving is supported for all four characters; outside-combat autopilot is Ironclad-only. Fixes for divergences, tests, panel work and outside-combat support for other characters are welcome. Contact: yongzhao.derek@gmail.com. The requirements below apply to every pull request.

## 先读

1. [四职业产品 spec](docs/product.md)：做成什么样，什么算“支持”。
2. [架构](docs/architecture.md)：目标结构和路线。
3. [四职业范围与分工](docs/multi-character.md)：模拟器现状、各职业的实现位置和验收方法。
4. [真值校准与夹具](docs/truth-calibration.md)：怎么校准自己的真值、夹具格式、`rng_state`、逐动作重放。
5. 改面板、游玩模式和按键：[面板与模式开发说明](docs/ui-development.md)，里面有代码位置、检查、实机测试和 PR 流程。

动手前先在 issue 里说一下要做什么，避免两个人改同一处。修偏离时，issue 里附上 F6 导出的诊断 JSON 和种子。

## 写在哪里

| 内容 | 位置 | 什么时候改 |
| --- | --- | --- |
| 产品范围、“支持”的定义 | `docs/product.md` | 支持范围变化时 |
| 结构和路线 | `docs/architecture.md` | 新增模块、接口、快照字段或部署形态时，和代码同一个 PR |
| 各职业的实现状态 | `docs/multi-character.md`、`overlay/coverage_manifest.json`（生成） | 实现或删除牌、遗物时 |
| 夹具格式、真值与重放规则 | `docs/truth-calibration.md` | 观测格式或重放规则变化时 |
| 面板、模式与按键 | `docs/ui-development.md` | 改面板时 |
| 发布说明 | GitHub Release 页、`WORKSHOP_DESCRIPTION*.md`、`WORKSHOP_PUBLISHING.md` | 维护者发布时 |

描述改动的文档跟着改动一起提交，不另写交接文件。

## 分支和 PR

- **外部贡献者**：fork 本仓库，从 `main` 开分支，PR 提到 `main`。
- **维护者**：直接在本仓库开分支。
- **分支名**：写职业和主题，例如 `silent/m1c-multi-select`、`fix/watcher-acceptance-20261207`；面板改动写功能，例如 `ui/no-potion-switch`。
- **范围**：一个 PR 只做一件事，比如一个职业的一组牌、一个偏离的修复或一个面板功能。不顺手重构共享代码，不夹带无关修复。
- **PR 说明**写清：
  - 改了哪些牌、遗物、能力，或修了哪个偏离（附种子和第一处差异）；
  - 每项依据的 Java 类名和方法名，只写名字，不贴代码；
  - 覆盖清单的变化；
  - 新增了哪些夹具和测试；
  - 在本地跑了哪些检查，以及是否在游戏里试过。
- **合并方式**：维护者用 merge commit 合并（历史里是 “Merge pull request #N”），合并后删掉分支。`main` 不强推。

## 提交

提交信息用一句英文说明行为变化，例如 `Wraith Form snapshot keeps its stack count (Java stores -N)`。改游戏规则时，把依据的 Java 类和方法写进信息里。

## 代码要求

1. **以原版 Java 为准。** 牌面描述、维基和你的印象都不算依据。拿不准的地方在 PR 里写出来，不要按猜测实现。
2. **仓库里不能有游戏代码。** 不贴反编译源码片段，不提交游戏 JAR、资源、字体、本地化文本。夹具只含状态数字和 ID。
3. **按职业放代码。** 每个职业的牌放在自己的分发文件里（如 `SilentCards.cpp`、`WatcherAttacks.cpp`）。枚举（玩家能力、`CardSelectTask` 等）只在末尾追加，不重排。
4. **没实现就保持未实现。** 不写近似实现，不让未完成的牌默认空操作。做不完的牌留在覆盖清单的“缺失”里，由求解前拒绝兜底。需要玩家选择的效果（弃牌、保留、预见、二选一）走现有的 `CARD_SELECT` 多选路径，各加一个 `CardSelectTask`，不跳过其中的选择。
5. **每个新实现都有覆盖。**
   - 至少一个原生夹具覆盖它，覆盖清单里从缺失变为已实现。
   - 机制复杂的（宝珠、姿态、预见、多选）另加 CTest 单元测试，模板见 `candidates/sts-ironclad-agent/combat_engine/tests/pen_nib_test.cpp`。
   - 测试的期望值从 Java 源码推出，不从你自己实现的输出抄。
6. **新的快照字段都是可选的。** 新增影响战斗的状态字段时：
   - 旧导出里缺这个字段，要按原来的行为导入；严格比较遇到缺字段，记为 `missing_observation`，不能算通过。
   - Mod 导出、快照构建、导入器和逐步校验在同一个 PR 里一起改。
   - 把它加进 `steam_mcts.CHARACTER_FIELDS` 和 `tools/check_character_fields.py`，并附一份 Java 侧的导出记录。
7. **不改其他职业的行为。** 别的职业现有夹具和检查的结果不能变。确实发现别处的错误，单独开 PR，附 Java 依据。
8. **不放宽比较。** 不给严格比较器（`candidates/sts-ironclad-agent/sim_patch/parity/core.py`）、随机数计数或终局校验加容差，不跳过字段。观测格式确实看不到的状态，按 `docs/truth-calibration.md` 的办法记为被挡住或不可观测。
9. **支持开关由维护者开。** `overlay/backend.py` 的 `SUPPORTED_CLASSES`、`SolverMod.SUPPORTED` 和局外全自动的开关，只在对应范围通过验收后由维护者打开。验收办法见 `docs/multi-character.md` 第 4 节，大致是：校准用例全过；在真值上 A0、A20 各跑 20 局整局，每个动作都比对，0 报错、0 分歧；其他职业的结果逐位不变。`tools/check_character_registry.py` 检查开关和登记一致。
10. **源码规范。** 文本文件用 LF 行尾；改 `sim_patch/` 或 `overlay/build_native.py` 注入的内容时同步更新对应哈希；C++17，不引入新的第三方依赖；Python 优先用标准库。

## 合并前

1. 克隆后运行一次 `python tools/install_git_hooks.py`。它装两个钩子：
   - **pre-push**：向本仓库推送时，检查被推送的提交及其新历史里没有 `reports/`、`evidence/`。
   - **pre-commit**：检查文本文件是不是 LF 行尾。`core.autocrlf=false` 时，一个写 CRLF 的工具会让整个文件显示为改动，真正的内容变化淹在噪音里。
2. 提交前在本地先跑：

   ```bash
   python tools/build_solver_runtime.py          # 构建原生引擎并运行 CTest
   python tools/check_local.py                   # 按 workflow 跑 smoke job 的全部步骤；跳过的不算通过
   python tools/coverage_manifest.py             # 实现或删除牌、遗物后重新生成覆盖清单，连同改动一起提交
   python tools/coverage_manifest.py --check     # 清单是否最新，已支持的职业有没有缺口
   python tools/check_step_replay.py             # 上游轨迹和维护者真值夹具逐动作重放
   python tools/truth_calibration/run.py --adapter "<你的适配器>" fixtures/calibration
   ```

   以及与你改动相关的其他 `tools/check_*.py`。
3. **卡牌费用**：真值来自游戏字节码。本地把解出的 class 树放进 `STS_GAME_CLASSES` 后，`python tools/check_card_costs.py` 会逐张比对已实现的牌。CI 没有游戏资源，那一步是 `--allow-skip`，它会打印 `SKIP` 和原因，而不是假装比对过。
4. **CI**：PR 必须通过 `.github/workflows/native-runtime.yml` 的全部作业。fork 来的 PR 跑 Ubuntu 和 Windows；macOS 作业在维护者自己的 Mac 上跑，只对本仓库的分支开。不删除、不跳过已有检查。期望值只能来自已校准的真值，不能为了通过检查手改。
5. **真值复核**：合并前维护者会用私有真值重放你新增的夹具。结果不一致时，维护者贴出第一处差异的路径，双方一起定位；问题出在你的真值时，维护者会补一个校准用例。

## 发布

发布由维护者做：先打 tag，再发 GitHub Release。正式版 Windows 和 macOS 各一个包，同时更新 Steam 创意工坊条目。带 `-beta` 的版本是预览版，GitHub 上标为预发布，不设为最新，不推到创意工坊。预览版的分支只改版本号；要修的问题先合进 `main`，再进下一个版本。

## 和编码代理一起工作

- 代理先读 [AGENTS.md](AGENTS.md) 和本文件。
- 一个任务对应一个分支、一个 worktree、一个写入者。
- 代理不能自己做的事，要逐次得到维护者授权：推送到本仓库、开 PR、合并 `main`、打 tag、发布、在 issue 或 PR 里发评论，以及启动真实游戏。
- 代理收尾时只有两种状态：已合并，或分支已推送并写清交接。交接要说清改了哪些文件、实际跑了哪些命令、结果如何。
- 代理的检查通过不等于维护者验收。

## 许可

本仓库采用 MIT 许可（见 [LICENSE](LICENSE)）。你提交的代码和文档按同一许可发布。第三方组件的来源和许可见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)，移动这些文件时保留原署名。
