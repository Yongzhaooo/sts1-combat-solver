# 四职业离线实验

[当前研究路线](https://github.com/vey-1/sts1-combat-solver/blob/c8da09881b97346f8007576063a1cec034d6885b/docs/performance/roadmap.md) · [P5-A 等待时间和 P5-B 试验边界](request_path.md) · [历史记录](../../docs/performance/README.md) · [验收条件](../../docs/performance/validation.md) · [耗时模型](../../docs/performance/benchmarks.md)

本目录只用于 Windows x64 离线测试。沿用项目的 Python 3.11、CMake、pybind11 和 Visual Studio 2022 x64 工具链。使用普通短路径的开发副本，按[构建指南](../../BUILDING.md)准备依赖。以下命令均从仓库根目录执行。保持默认断言开启，取消任何额外的 STS 配置覆盖，使用全新的输出文件名。

## 先核对原版和候选版

```sh
python tools/build_solver_runtime.py
python tools/performance/verify.py ref --out ../reference.jsonl
python tools/performance/build.py p5
python tools/performance/verify.py p5 --compare ../reference.jsonl --out ../probe.jsonl
```

把两条命令中的 p5 换成下表对应的名称。每次加载单一扩展，生成文件和二进制只放在 overlay/build/performance 下。切换上游版本时从全新构建开始，源代码定位失败就停止。脚本不会安装到游戏目录。

| 名称 | 操作 |
|---|---|
| ref | 直接加载当前标准运行时，无需 build.py |
| p1 | 请求内复用已经完成的束搜索轮次 |
| p3 | 复用状态和前缀，打开额外校验 |
| p4 | 等价状态、变化记录和复原，固定根另查撤销、重做、兄弟节点和错误合并 |
| p5 | 随机间隔采样线程周期，平均目标间隔 500 微秒 |
| flow | 在束搜索、树搜索和随机模拟中按动作统计回调和出队前队列深度 |
| turns | [按动作采样工作线程周期](turns.md)，避免逐次计时 |
| writes | 单独计数队列写入、抽牌和弃牌 |
| replay | 在 writes 基础上记录树路径摘要及前缀缓存跳过的动作数 |
| breakdown / breakdown_k1 | [按阶段划分独占周期](breakdown.md)，使用原始键或 K1 |
| copy_members / copy_audit | [拆分状态赋值成本，独立核对复制内容与容器容量](copy_parts.md) |
| same_direct / same_skip / same_audit | [对照直接复制和先判等，另测三个列表的相等率](same.md) |
| overlap | [P5-B 普通束搜索跨预算和跨束宽重复推进抽样](overlap.md) |
| width_cost / width_cases | [P5-C 分束宽采样耗时，另计父状态分组、连续出牌和排除原因](width.md) |
| stream_key / stream_fast | [P5-C 在 K1 上合并复制与散列，分别用于抽样回放和无采样交叉计时](width.md) |
| scope_key | [P5-D 在同一扩展比较 SIMD 启用范围，另测原版精简与推荐的等待时间](wait.md) |
| hash_only / pack_only | K1 的两个独立对照，仅替换散列或仅压缩卡牌字段 |
| k1 | 紧凑键、独立解码和碰撞测试 |
| k2 | 同一父状态分批处理动作，减少复制 |
| audit | K2 加逐项比对、错误状态、错误动作顺序及取消测试 |

默认每职业两例，预算 1000。对照和候选可同时加 `--budget 8000`。加 `--budget 250` 切换到 511 份夹具。错误、输入字节、每步状态与合法动作的摘要、路线和终局都参与对照。拒绝导入的局面记录原因，退出码 2 表示存在未验证输入，查看程序输出以区分参数错误。使用另一个已构建的原版时给 ref 添加 `--runtime ../upstream`。跨版本必须重新生成对照。

## 再测完整请求

```sh
python tools/performance/run_requests.py ref --out ../requests.jsonl
python tools/performance/run_requests.py p5 --compare ../requests.jsonl --out ../sampled.jsonl
python tools/performance/profile_report.py ../sampled.jsonl
python tools/summarize_requests.py ../sampled.jsonl
```

沿用仓库的 10 个请求、4 个工作线程和预算 8000。可以在两条 run_requests.py 命令末尾指定同一组输入路径来缩小样本，此时给 profile_report.py 加 `--expected` 和实际请求数。报告分阶段和分活动分别汇总独占周期，两个表不能相加。最后三列表示某一项快 2 倍、10 倍和完全免费时的条件倍率。采样和校验本身会增加耗时。用不带采样的独立构建做端到端测速。

## 上游 f4fdeec 整合后的 P5 复测

7 种扩展分别与未改动的上游对照，预算 1000 的四职业 8 个固定根共 422 步一致。P4 另查多层撤销和重做。每种扩展各跑过一次单请求对照。P5 进一步跑完 10 个请求，选中和推荐分支、所有计划与资源、模拟数及首条指令均与上游一致。样本中战士 1 场、机器人 9 场。

本轮有 30 次原生调用，10,943,040 次模拟，82,982,937 次束搜索等状态推进。带探针累计等待约 114.93 秒，原生工作线程累计 177.27 秒。只有单轮，机器负载未隔离，不能计算可靠的版本加速比。

共 215,379 个有效周期样本，未归类尾段约为已归类周期的 0.006%。表中倍率假设只将这一项成本降到零，其他工作固定。阶段和活动彼此重叠。

| 分类 | 开销 | 工作线程周期占比 | 理论上限 |
|---|---|---:|---:|
| 阶段 | 束搜索 | 70.13% | 3.348× |
| 阶段 | 随机模拟 | 16.51% | 1.198× |
| 阶段 | 树搜索其余部分 | 13.29% | 1.153× |
| 阶段 | 计划外层 | 0.07% | 1.001× |
| 活动 | 状态复制 | 22.71% | 1.294× |
| 活动 | 去重键 | 16.18% | 1.193× |
| 活动 | 队列回调 | 12.76% | 1.146× |
| 活动 | 合法动作 | 6.01% | 1.064× |
| 活动 | 分组排序 | 5.67% | 1.060× |

复制、去重键和排序合计 44.56%，全部消除的条件上限约 1.804×。要实现 100×，总耗时中保持不变的部分最多只能占 1%。下一轮需同时评估树搜索和束搜索共用的战斗推进、调用调度和其余等待。

## P5 · 动作和队列观测

flow 单独构建，默认运行时和 p5 采样版均不包含这些计数器。使用上面生成的 reference.jsonl 和 requests.jsonl。每次用新的输出文件名。

```sh
python tools/performance/build.py flow
python tools/performance/verify.py flow --compare ../reference.jsonl --out ../flow-eight.jsonl
python tools/performance/flow_report.py ../flow-eight.jsonl --fixed
python tools/performance/run_requests.py flow --compare ../requests.jsonl --out ../flow-ten.jsonl
python tools/performance/flow_report.py ../flow-ten.jsonl
```

先检查每条命令的退出码。报告只消费通过对照的日志，另查每次调用的束搜索动作数与原生推进数。若已单独取得结构分支的 check_search_work.py，再用它比较两份完整请求统计。只在工作分配应一致时使用。

探针按原生动作类型归类，不做网络编号转换。每个线程在一次原生 plan 开始时清零。在 executeFront 之前记录包括队首的队列长度。卡牌队列出队与怪物行动单列。每行依次为动作数、卡牌队列处理次数、怪物行动调用次数、回调总数、最高深度及五档回调数。原始实验字段中不存回调总数，汇总时将五档相加。站点和动作类型是同一组数据的两种切分，不能相加。outside 单列探针动作范围外的回调，不推测其归属。

| 样本 | 观测动作数 | 回调次数 | 队列长度峰值 |
|---|---:|---:|---:|
| 四职业各两例，预算 1000 | 4,054,433 | 17,350,769 | 5 |
| 完整请求 10 例，预算 8000 | 203,587,929 | 1,113,439,098 | 18 |

完整请求含战士一例、机器人九例。回合结束动作 43,430,731 次，占 21.33%，其间回调 687,365,348 次，占 61.73%。平均每次结束回合处理 15.83 次回调，普通出牌为 3.10 次。另有 6,308 次回调在动作范围外。97.81% 的出队发生在深度 1 到 4。机器人第 33 层自动机 Echo/Rebound 的索引 2、预算 32000 调用中，随机模拟出牌有 6 次出队深度超过 16。保留动态扩容。峰值仅代表观测时刻，不能当作容量上限。

四职业固定根共 422 步与原版一致。完整请求的 30 次调用、10,943,040 次模拟、82,982,937 次推进与结构版一致。预算 250 的完整夹具中，354 份可比、17,969 步一致，157 份因缺少观测被两边拒绝。计数探针本身增加开销，事件占比不能代替周期占比。下一步单独测量回合结束路径的周期和队列写入，保留回调顺序和扩容语义。

## P1 对照与反例

```sh
python tools/performance/build.py p1
python tools/performance/run_requests.py p1 --compare ../requests.jsonl --out ../checkpoints.jsonl
python tools/performance/run_requests.py ref --width 128 --compare ../requests.jsonl --out ../narrow.jsonl
python tools/performance/p1_controls.py warm --compare ../requests.jsonl --out ../warm.jsonl
python tools/performance/p1_controls.py proposal --compare ../requests.jsonl --out ../small.jsonl
```

宽度可设 128、512、2048。warm 只对完全相同的输入连续重试三次。proposal 每种策略最多给 64 次原生模拟。缩小宽度和预算可能故意触发非零退出，查看 matches、计划和模拟数。只有正常预算下的首次请求参加百倍目标验收。不要提交输出、原始快照或本地二进制。
