## 四职业战斗求解器

QQ 交流群：**232459269**。觉得有用请到 [GitHub](https://github.com/Yongzhaooo/sts1-combat-solver) 点个 Star。

v1.1.0：正式支持静默猎手和观者的战斗求解：两个职业的全部奖励池牌（各 71 张）、初始牌和职业遗物都已实现，观者的姿态、真言、预见、保留和许愿也都支持；局外全自动仍只支持战士。修复静默猎手内脏切除打出或弃掉后的费用、观者腾跃额外回合里抽牌减少被提前移除、弯曲铁钳和怀表同时在时升级了错的牌、地精首领鼓舞的格挡、活力对雷霆打击每一段都生效、机器人循环在抽牌前触发、战斗中生成的力场费用、核电池加赌博筹码开局选牌时停机，以及已离场怪物的意图干扰自动执行。搜索在决策不变的前提下更快；有蜥蜴尾巴等复活时，进度在确认前标为“复活未验证”。感谢有事问春风的观者姿态引擎，destire-mio 的 sts-silent-gpu 提供静默猎手对照轨迹，感谢 @vey-1、@IgnotusJee、@lifuxiaojiedegou、@Maryi79 的修复与报告。

你负责构筑和选路，它负责战士、故障机器人、静默猎手和观者的战斗：执行一步、本回合或整场。会自动用药、战后换药，并规划遗物计数和击杀时机。搜索量按幕和房间分配，设置里可切高速（1/20 搜索量）或连胜（前三幕不降搜索量）。

![战斗面板](https://raw.githubusercontent.com/Yongzhaooo/sts1-combat-solver/main/docs/images/panel-zh.png)

**全自动爬塔（早期，仅战士）：**开局选择待命、战斗全自动或 AI全自动，F9 回到待命。AI全自动在训练环境 2,442 局 A20 三钥匙心脏胜率 73.1%，请当试玩功能。

**让 AI agent 来玩：**把这句话发给 Claude Code、Codex 等 agent：“阅读 https://github.com/Yongzhaooo/sts1-combat-solver/blob/agent-play/AGENT_PLAY.md ，按里面的步骤检查并配置我的杀戮尖塔模组，然后用求解器帮我自动爬塔。”

**安装与按键：**订阅本模组、ModTheSpire 和 BaseMod，选择“使用模组启动”。支持 Windows x64 和 Apple Silicon Mac。F10 执行或暂停这场战斗，F9 停止，F8 收起，F7 导出地图，F6 导出诊断日志（仅存本机）。
搜索量有上限，不保证最优。SaveStateMod、Undo 等改动战斗或随机数的模组不兼容。辉眼（默认关闭）会显示隐藏随机信息。

欢迎修偏离、补测试：见 GitHub 上的 CONTRIBUTING.md，或发邮件至 yongzhao.derek@gmail.com。
