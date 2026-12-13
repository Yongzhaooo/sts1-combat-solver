## 四职业战斗求解器

QQ 交流群：**232459269**。觉得有用请到 [GitHub](https://github.com/Yongzhaooo/sts1-combat-solver) 点个 Star。

v1.1.1：四职业战斗求解提速。与 v1.1.0 在同一台 Windows 电脑上用四线程回放 8 局 A20 的 159 场战斗，累计求解与推荐等待从 372.94 秒降至 277.51 秒，减少 25.59%。159 场推荐路线一致，3 场精英战的备选路线有变化。修复没有可执行路线时继续战斗报错的问题，并按 BaseMod 规则处理零球位时获得首个充能球。感谢七月流火（猫火，@vey-1）长期参与测试、提供反馈，并贡献共享求解框架和修复。

你负责构筑和选路，它负责战士、故障机器人、静默猎手和观者的战斗：执行一步、本回合或整场。会自动用药、战后换药，并规划遗物计数和击杀时机。搜索量按幕和房间分配，设置里可切高速（1/20 搜索量）或连胜（前三幕不降搜索量）。

![战斗面板](https://raw.githubusercontent.com/Yongzhaooo/sts1-combat-solver/main/docs/images/panel-zh.png)

**全自动爬塔（早期，仅战士）：**开局选择待命、战斗全自动或 AI全自动，F9 回到待命。AI全自动在训练环境 2,442 局 A20 三钥匙心脏胜率 73.1%，请当试玩功能。

**让 AI agent 来玩：**把这句话发给 Claude Code、Codex 等 agent：“阅读 https://github.com/Yongzhaooo/sts1-combat-solver/blob/agent-play/AGENT_PLAY.md ，按里面的步骤检查并配置我的杀戮尖塔模组，然后用求解器帮我自动爬塔。”

**安装与按键：**订阅本模组、ModTheSpire 和 BaseMod，选择“使用模组启动”。支持 Windows x64 和 Apple Silicon Mac。F10 执行或暂停这场战斗，F9 停止，F8 收起，F7 导出地图，F6 导出诊断日志（仅存本机）。
搜索量有上限，不保证最优。SaveStateMod、Undo 等改动战斗或随机数的模组不兼容。辉眼（默认关闭）会显示隐藏随机信息。

欢迎修偏离、补测试：见 GitHub 上的 CONTRIBUTING.md，或发邮件至 yongzhao.derek@gmail.com。
