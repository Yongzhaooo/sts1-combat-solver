# STS1 Combat Solver：杀戮尖塔四职业战斗求解器

> **本 fork 的四职业性能优化** · [项目进度与复现](docs/performance/README.md) · [百倍目标与路线图](docs/performance/roadmap.md) · [回归标准](docs/performance/validation.md)

[English](README.md)

《杀戮尖塔 1》战士、故障机器人、静默猎手和观者的本地战斗求解器。它搜索整场战斗的出牌和用药路线，可以逐步执行、自动打每场战斗，战士还能全自动爬塔。觉得有用请给仓库点个 Star。QQ 交流群：**232459269**。

![铁甲战士梦见指挥尖塔前线](assets/ironclad-hospital-meme.jpg)

## 安装

[订阅 Steam 创意工坊](https://steamcommunity.com/sharedfiles/filedetails/?id=3814773843)，同时订阅 ModTheSpire 和 BaseMod，选择“使用模组启动”并勾选 BaseMod 和求解器。也可以从 [Releases](https://github.com/Yongzhaooo/sts1-combat-solver/releases) 下载安装包。支持 Windows 10/11 x64 和 Apple Silicon Mac（macOS 11+），无需另装 Python；详见 [Windows 安装](WINDOWS_INSTALL.md)、[Mac 安装](MACOS_INSTALL.md)和[源码构建](BUILDING.md)。

## 使用

![战斗面板](docs/images/panel-zh.png)

每局开始时选择模式，面板上随时可改：**待命**由你点“计算”和“执行”；**战斗全自动**自动打每场战斗（含用药）；**AI全自动**连局外一起交给求解器（仅战士）。搜索量按幕和房间自动分配，设置里可切**高速**（1/20 搜索量）或**连胜**（前三幕不降搜索量）。自动换药规则见[药水分数表](POTION_POLICY.zh-CN.md)。

| 键 | 作用 |
| --- | --- |
| `F10` | 执行或暂停这场战斗，没算时先计算 |
| `Enter` | 确认用药路线编号，或恢复这场战斗的自动执行 |
| `F9` / `F8` / `F7` | 停止并回到待命 / 收起面板 / 把地图和路线存成桌面 PNG |
| `F6` | 导出诊断包 |

遇到问题按 `F6` 导出诊断包，发到 QQ 群或 [Issues](https://github.com/Yongzhaooo/sts1-combat-solver/issues)。数据只存在本机，不会自动上传，分享前请看[隐私说明](PRIVACY.zh-CN.md)。

## 全自动爬塔（早期，仅战士）

局外决策由一个小网络打分，路线由人工校对的规则决定，战斗交给求解器。训练环境 2,442 局 A20 三钥匙心脏胜率 73.1%。已知问题：升级偏少、构筑缺少思路、容易满血进前几层的精英。

想让 AI agent 来玩，把这句话发给 Claude Code、Codex 等 agent：

> 阅读 https://github.com/Yongzhaooo/sts1-combat-solver/blob/agent-play/AGENT_PLAY.md ，按里面的步骤检查并配置我的杀戮尖塔模组，然后用求解器帮我自动爬塔。

## 局限

- 搜索量有上限，不保证最优；燃烧契约调牌序、异蛇之油和一些小循环上仍不如顶尖玩家。
- `SaveStateMod`、Undo 等改动战斗规则或随机数的模组不兼容，设置页会提示。
- 种子预知和辉眼（默认关闭）会显示正常游玩看不到的随机结果。

## 参与开发

欢迎修偏离、补测试和把局外全自动扩到其他职业：先读[参与开发](CONTRIBUTING.md)、[四职业范围](docs/multi-character.md)和[架构](docs/architecture.md)。联系邮箱：yongzhao.derek@gmail.com。

## 致谢

感谢七月流火（猫火）长期测试与反馈；感谢[有事问春风](https://github.com/yang6688866)完成并维护故障机器人引擎和观者姿态引擎；感谢 @vey-1、@IgnotusJee、@lifuxiaojiedegou、@Maryi79 的修复与报告。

感谢 [gamerpuppy/sts_lightspeed](https://github.com/gamerpuppy/sts_lightspeed) 的 C++ 战斗模拟与搜索，[destire-mio/sts-ironclad-agent](https://github.com/destire-mio/sts-ironclad-agent) 的 `combat4r` 与 Python 绑定以及 sts-silent-gpu 的静默猎手对照轨迹，[ForgottenArbiter/CommunicationMod](https://github.com/ForgottenArbiter/CommunicationMod) 的通信桥；版本与许可见[第三方声明](THIRD_PARTY_NOTICES.md)。《杀戮尖塔 2》项目 [StS2.RandomForeseer](https://github.com/hotwords123/StS2.RandomForeseer) 和 [CombatSolver](https://github.com/Torch1230/CombatSolver) 提供了思路参考，本仓库未包含它们的代码。
