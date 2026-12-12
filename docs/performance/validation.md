# 四职业回归标准

保持输入字节、预算、线程上限和运行配置一致。先用未改动的同版上游构建独立对照，再在候选分支构建。在仓库根目录执行，替换示例对照目录。使用默认 Python 断言，输出路径应为空。

```sh
python tools/build_solver_runtime.py
python tools/check_request_stats.py
python tools/check_headless_planner.py
python tools/check_four_class_core.py --runtime ../upstream --out ../four.json
python tools/check_four_class_core.py --compare ../four.json
python tools/check_local.py
```

固定根检查每个职业两个局面，预算 1000。原始状态必须保持不变，不能触发内存截断。依次比较合法动作及顺序、动作编码、每一步的状态摘要、胜负、生命、战后生命、上限、评分及模拟数。用[完整请求](benchmarks.md)另外检查所有可选分支、金币、药水、复活资源、选中与推荐分支以及第一条游戏指令。跨版本测试时，在对照副本使用同一份 benchmark_requests.py 并关闭统计。出现中断、缺行或差异即停止接入。

## 对照 f4fdeec 的本地记录

结构分支与原版在 Windows 上各通过 51 项 CTest。结构分支本地检查 67/67，另用本地游戏包运行 distill2 检查。四职业固定根合计 422 步一致，10 个完整请求全部一致。此次侧重合并正确性，机器负载未隔离，不据此更新速度基准。

用[实验分支的 verify.py](https://github.com/vey-1/sts1-combat-solver/tree/perf/experiments/tools/performance) 按预算 250 核对整个夹具集。两边使用相同的输入清单和文件摘要，354 份可求解，17,969 步一致。另 157 份导入失败，两边拒绝原因相同，程序以退出码 2 标记覆盖不全。

| 职业 | 已比对 | 未验证 | 缺失字段 |
|---|---:|---:|---|
| 战士 | 7 | 0 | — |
| 猎人 | 22 | 0 | — |
| 机器人 | 61 | 155 | Jaw Worm 内部招式 152，Louse 咬击伤害 3 |
| 观者 | 264 | 2 | Expunger 的 X 值 |

七种实验扩展各自只完成上述 8 个固定根的新版对照。完整请求只含战士和机器人。没有通过游戏实机验证、跨平台测试或独立游戏逐步对照来证明所有局面均等价。
