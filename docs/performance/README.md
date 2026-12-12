# 四职业战斗求解性能优化

目标是让首次求解提速 **100 倍**，同时保留每个职业的求解结果。**目标尚未达到**。当前采用共享规划器和按卡牌归属分发的模拟器，性能统计默认关闭。K1 和 K2 仍为离线实验。

| 分支 | 用途 |
|---|---|
| [main](https://github.com/vey-1/sts1-combat-solver/tree/main) | 同步上游 |
| [perf/architecture](https://github.com/vey-1/sts1-combat-solver/tree/perf/architecture) | 共享内核、测量工具和四职业回归 |
| [perf/experiments](https://github.com/vey-1/sts1-combat-solver/tree/perf/experiments/tools/performance) | 在独立目录构建的研究原型 |

[路线图](roadmap.md) · [结构说明](architecture.md) · [基准与上限](benchmarks.md) · [验收](validation.md) · [技术取舍](decisions.md)

| 阶段 | 研究问题 | 结论 |
|---|---|---|
| [P0](experiments/P0.md) | 请求时间在哪里消耗 | 最慢三场占大部分等待 |
| [P1](experiments/P1.md) | 改宽度、缓存或小预算能否达标 | 缓存热命中不计首次求解，缩预算改变结果 |
| [P2](experiments/P2.md) | 四职业能否共用规划器 | 已接入结构分支 |
| [P3](experiments/P3.md) | 能否减少状态复制和前缀重放 | 收益有限 |
| [P4](experiments/P4.md) | 不同动作顺序是否频繁汇合 | 跨路径复用稀少 |
| [P5](experiments/P5.md) | 底层计算和内存能提速多少 | K1 有正向信号，K2 整批未改善 |

先按[构建说明](../../BUILDING.md)准备开发环境，再按[验收文档](validation.md)复核。新上游整合基点为 `f4fdeec`。历史实验基于 `4fc1b22` 及其本地改动，结果只在标明的样本和构建范围内成立。
