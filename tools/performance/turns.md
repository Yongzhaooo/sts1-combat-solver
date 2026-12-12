# P5 · 结束回合的周期与写入

**partial**。在 10 个请求中，结束回合的执行占工作线程采样周期约 16.82%。即使这一段完全免费，其他成本不变的整体上限也只有约 1.20×。单独优化这段无法达到首次请求 100×。两种探针的求解结果与原预算一致。不同进程实际重放的树搜索动作数有差异，未通过跨进程计数完全相同的验收。

## 周期和事件分开测

沿用 [flow](README.md) 的动作入口。turns 使用 Windows 工作线程周期采样，随机间隔的目标均值为 500 微秒。标签覆盖执行动作时同步触发的效果、怪物行动和抽牌。按发起动作分类。未进入这些入口的周期归在 outside，包含搜索控制、状态复制等。短样本和调度可能影响归属。30 次原生调用取得 263,595 个有效样本，尾段约为已归类周期的 0.004%。

| 动作入口 | 周期占比 | 局部快 2 倍时整体倍率 | 局部免费时理论上限 |
|---|---:|---:|---:|
| 结束回合 | 16.823% | 1.092× | 1.202× |
| 出牌 | 14.842% | 1.080× | 1.174× |
| 单选 | 0.993% | 1.005× | 1.010× |
| 药水 | 0.058% | 1.000× | 1.001× |
| 动作入口之外 | 67.283% | 1.507× | 3.057× |

上限使用未四舍五入的周期分数。全部观测动作降至零的条件上限约 1.486×。这是线程工作量的估计。没有用插桩版本推算端到端实测加速。

writes 独立测量 BattleContext.cpp 中标记的逻辑操作。front 和 back 是动作队列两端入队，simple 是其中的简单函数载荷，grow 是入队前队列已满的次数。card_push 单列卡牌队列写入，draw 记录传入 cards.draw 的牌数，discard 是标记的 moveToDiscardPile 调用。其他文件中的直接写入不计，不能换算为实际内存写入字节。

| 操作 | 全部观测 | 由结束回合触发 | 比例 |
|---|---:|---:|---:|
| 动作入队 | 1,104,117,000 | 695,970,895 | 63.03% |
| 抽牌 | 220,500,233 | 161,563,198 | 73.27% |
| 移到弃牌堆 | 219,572,624 | 90,023,459 | 41.00% |

动作队列有两次满容量入队，均出现在出牌期间。保留扩容。不要把回调次数当作周期或将不同进程的数据相除估算单次耗时。

## 对照与首处分歧

- turns 和 writes 各自与上游固定根对照，四职业 8 例 422 步一致。预算 250 的 511 份输入，354 份可比，共 17,969 步一致。机器人 155 份、观者 2 份两边都因缺少观测被拒绝。
- 完整请求含战士 1 例、机器人 9 例。两个版本都与结构版逐次核对了 30 次调用、10,943,040 次模拟和 82,982,937 次状态推进，路线、终局资源、推荐和指令一致。统计中的推进数不含全部树路径重放。
- 额外要求 writes 与先前 flow 的执行次数完全一致。觉醒者首例 tree.card 多 17 次、回调多 42 次。完整请求首个不同项在 creative-ai-root-0 的 tree.card，动作数相同但回调少 12 次。差异只见于 tree 类。即使复跑完全相同的 flow 二进制，觉醒者 tree.card 也比首轮多 286 次。
- 树搜索按节点地址选缓存槽。缓存命中后可以从中间状态继续，碰撞会增加实际重放。replay 增加独立检查，按类型累加实际执行与缓存跳过的动作。首次填充根缓存所执行的一步只计一次。三次独立进程中，觉醒者执行数分别为 75,880、76,011、75,985，跳过数为 74,000、73,869、73,895，合计均为 149,880。8 个固定根分别核对树路径摘要、各类型合计及非树站点，均一致。摘要用于定位差异，无法证明所有历史运行中的每次差异都只来自缓存。
- 下一步可在同一进程同一搜索中按阶段和动作交叉采样，优先拆分入口之外的 67.28%。保留原有预算、缓存策略及四职业验证。

## 复跑

先按 [README](README.md) 构建标准运行时，生成 reference.jsonl、requests.jsonl 及 flow 两份日志。使用独立进程和新的输出文件名。以下命令在仓库根目录执行。

```powershell
python -B tools/performance/test_turn_report.py
foreach ($mode in 'turns','writes') {
    python -B tools/performance/build.py $mode
    if ($LASTEXITCODE) { throw 'build' }
    python -B tools/performance/verify.py $mode --compare ../reference.jsonl --out "../$mode-eight.jsonl"
    if ($LASTEXITCODE) { throw 'roots' }
    python -B tools/performance/run_requests.py $mode --compare ../requests.jsonl --out "../$mode-ten.jsonl"
    if ($LASTEXITCODE) { throw 'requests' }
}
python -B tools/performance/turn_report.py ../flow-eight.jsonl ../turns-eight.jsonl ../writes-eight.jsonl --fixed
python -B tools/performance/turn_report.py ../flow-ten.jsonl ../turns-ten.jsonl ../writes-ten.jsonl --diagnostics
```

上面两条报告命令单独判断。默认遇到首处分歧即失败。诊断模式遇到执行次数差异会列出两份独立统计并返回 2，禁止据此宣称计数一致。另用结构分支的 check_search_work.py 比较两组完整请求和结构版带统计的对照。诊断前缀重放时运行以下命令。

```powershell
python -B tools/performance/build.py replay
foreach ($i in 1,2,3) {
    python -B tools/performance/verify.py replay --compare ../reference.jsonl --out "../replay-$i.jsonl"
    if ($LASTEXITCODE) { throw 'replay' }
}
python -B tools/performance/check_replay_counts.py ../replay-1.jsonl ../replay-2.jsonl ../replay-3.jsonl
```
