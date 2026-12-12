# P5-C · 束宽、批处理机会与去重键

**partial**。先在普通版找开销，再用独立构建测紧凑键 K1 上的增量。默认运行时、估值、搜索顺序、药水、战斗状态、合法动作、候选路线、预算、统计 v1 和模型接口均不改。实验不安装到游戏。100× 的冻结验收线仍为 10 个请求合计 1.368553216 秒。

## 哪些工作值得加速

[独占周期采样](breakdown.md)按最内层活动计费，按外层搜索阶段和束宽归类。宽度即每层保留的候选数上限。普通版 width_cost 在 30 次调用中得到 203,387 个有效样本，归类 395,331,264,311 个工作线程周期，尾段占 0.0084%。逐调用核对分项和尾段与总周期、样本数、允许出现的阶段，且有宽度 2048 推进的调用须有对应样本。并行线程时间有重叠。

| 阶段 | 全部周期占比 | 其中动作执行 | 其中状态管理 | 其中去重 |
|---|---:|---:|---:|---:|
| 束宽 2048 | 32.771% | 17.524% | 32.282% | 25.592% |
| 束宽 512 | 23.825% | 19.600% | 31.979% | 25.168% |
| 束宽 128 | 7.242% | 23.175% | 30.261% | 23.265% |
| 束宽 32 | 1.650% | 28.206% | 19.541% | 25.744% |
| 路线精简 | 4.815% | 21.263% | 28.925% | 25.862% |
| 树搜索 | 12.803% | 50.635% | 13.367% | 0% |
| 随机模拟 | 16.784% | 77.457% | 0% | 0% |
| 规划其他 | 0.110% | 0% | 0% | 0% |

仅宽度 2048，复制状态占 30.423%，编码键 11.450%，写入键 1.981%，散列 9.073%，查表 3.088%，排名及路径处理 11.925%（含排序 8.314%），合法动作 3.100%，其他 9.576%。动作执行含出牌 6.341% 和结束回合 10.706%。结构对照的第 16、18、8 层分别推进 16,398,261、14,704,064、3,934,288 次，消耗 47.286、28.335、6.555 工作线程秒，吞吐分别为每工作线程秒 346,787、518,938、600,242 次。

把每次调用的宽度 2048 内占比乘以相应的结构对照阶段时间。按请求、分支索引和同索引调用顺序对齐，按 [P5-A](request_path.md) 重新选取每轮最慢分支。以 157.918 秒的带统计对照为起点，假设只把该项降至零，保留其他时间和调度余量。下表为有条件的等待时间上限估算，各行有重叠。

| 仅宽度 2048 | 可省秒数 | 整组倍率 |
|---|---:|---:|
| 状态管理 | 25.149 | 1.1894× |
| 去重 | 19.562 | 1.1414× |
| 状态管理和去重合计 | 44.711 | 1.3949× |
| 动作执行 | 13.525 | 1.0937× |
| 排名及路径处理 | 9.191 | 1.0618× |
| 仅排序 | 6.350 | 1.0419× |
| 仅写入键与散列 | 8.426 | 1.0564× |

## 分组和排除原因

width_cases 逐父状态统计实际执行的动作，保留提前停止，另列循环宏推进。逐调用逐束宽复核推进总量及 [P5-B](overlap.md) 的排除数。先排除精简与循环专用轮次，再排除非普通决策或已终局、待执行回调、队列容量异常、待处理卡牌。队列非空另作独立计数，原因可能重叠。

宽度 2048 下 11,938,112 次父状态展开执行了 35,036,613 个动作。同一父状态内按顺序每四个一组能覆盖 14,571,748 个动作（41.59%），每八个一组只能覆盖 228,088 个（0.65%）。若要求相邻出牌的 CardId 相同，即使允许实例和目标不同，18,859,899 次出牌中两路覆盖 1,539,556 次，四路 7,584 次（0.0402%），八路 0 次。组尾余数不跨父状态。暂停按同种牌四路同时执行的方向。

第 33 层 Echo/Rebound 的 8 次调用未进入宽度 2048。随机模拟占 29.921%，树搜索 11.816%，精简 12.057%，宽度 512 占 29.698%。排除的 18,003,836 次推进中，7,280,000 次属于精简，10,723,836 次属于非普通决策或已终局。独立观察到回调非空 14,196,524 次、待处理卡牌非空 43,092 次，前两项已覆盖它们。不能由此推断队列总为空。

## 去重键的小试验

K1 先复制，再按 8 字节散列。候选在全部束宽下用 SSE2 每次读写 16 字节，同时分两路更新散列，尾部只复制剩余字节。三项一起变化，包括散列算法、向量运算和合并遍历。完整字节比较决定是否相同，保留 256 个强制同散列键、原版独立解码与逐步对照。另查 0 到 512 字节、非对齐地址、两端哨兵、标量散列和复制结果。

stream_key 只在宽度 2048 按分支索引从第一个键起每 257 个取一个，单索引键内容限 32 MiB，原始键不落盘。10 个请求产生 18,509,263 个键，取到 72,022 个，共 16,036,948 字节。请求结束后固定一个逻辑核，在同一进程按索引拼接回放。先核对每个键与每次插入决定，再交叉跑六轮，每轮每版 24 遍，逐遍清空集合。样本跨层拼接，缓存和集合大小与真实搜索有别。

局部门槛为六轮至少四轮更快且中位时间降幅至少 5%。六轮全部更快，K1 中位 152.172 毫秒，候选 113.083 毫秒，局部 1.346×。该时间包含复制、散列、集合插入和清空。

## 完整请求

stream_fast 在生成时移除采样调用。K1 和候选各用全新进程，保留相同的请求统计，最多四个工作线程，不绑核。每组按相同次序跑全部 10 例，含导入与推荐，进程启动、通信和事后回放不计时。前两轮交换先后顺序，须两轮都更快且整组总耗时中位数至少降低 1% 才追加两轮。四轮门槛为至少三轮更快且中位数至少降低 1%。有新增差异、截断或仅局部收益时停止接入。

| 轮次与先后 | K1 合计秒 | 候选合计秒 | K1 最慢请求秒 | 候选最慢请求秒 |
|---|---:|---:|---:|---:|
| 1，K1 先 | 108.331 | 104.394 | 37.345 | 38.738 |
| 2，候选先 | 103.491 | 99.105 | 35.601 | 35.863 |
| 3，K1 先 | 119.317 | 110.705 | 42.126 | 40.853 |
| 4，候选先 | 124.772 | 121.224 | 45.256 | 53.512 |

四轮均更快。整组总耗时的中位数为 113.824 → 107.549 秒，下降 5.513%，相对 K1 为 **1.0583×**。各组单次原生调用的最大记账内存均为 871,390,656 字节，未统计进程总驻留峰值。每组 30 次调用、10,943,040 次模拟、82,982,937 次束搜索相关推进。预算和阶段工作量、各分支结果、选中路线、推荐和首条指令均与结构基线一致。三种带观测的构建也各跑一组，按同一标准核对，耗时不参与比较。

分请求看四轮中位数，第 16 层从 32.879 降至 28.365 秒，第 18 层从 32.189 降至 28.295 秒。但第 33 层 Echo/Rebound 四轮都慢，从 36.939 升至 39.796 秒（+7.733%），同层 Stasis 从 0.302 升至 0.349 秒，第 8 层从 8.104 升至 8.759 秒。最慢请求取每组十例最大值，等于最近秩法的第 95 百分位。五个较短请求的中位数变化均小于 3 毫秒。分项中位数不相加。

**决定**。达到相对 K1 的筛选门槛，仅保留实验。机器负载未隔离，K1 自身也在 103.491 到 124.772 秒间波动。实际改动覆盖全部宽度，对照是 K1，和上面的普通版单宽度上限口径不同。没有同批原版交叉计时，不能用历史日志推断相对默认版的实测加速。下次先复核第 33 层，比较仅在宽度 2048 启用与全部启用，单列树搜索与精简。另按 P5-D 复核调度余量。保留四职业与全部请求的验收条件。

## 质量与复跑

Windows x64、MSVC Release、Python 3.11.9。四个新构建均对照 f4fdeec，四职业各 2 个固定根，预算 1000，共 422 步一致。预算 250 的 511 份夹具，战士 7、猎人 22、机器人 61、观者 264，共 354 份可比，17,969 步一致。机器人 155 份、观者 2 份缺观测，双方都拒绝，退出码 2。固定根没有宽度 2048 推进，低预算夹具仅两份机器人和一份猎人触及该宽度。完整请求只有战士 1 例、机器人 9 例。未做游戏实机、其他平台和模型联合验收。

另用独立上游对照把四职业 8 个固定局面的预算提升到 8000。K1 和 stream_fast 均通过 527 步比对，含每步状态摘要、合法动作与顺序、选中路线及终局。固定根是单次规划，未覆盖完整请求的多分支调度。

沿用 [P5-B](overlap.md) 的八根、全量、完整请求对照及 overlap 日志。结构工作树独立检出 c8da098，上游副本 f4fdeec。以下从实验仓库根运行，输出文件和目录须为新路径。低预算返回 2 时核对拒绝数量和原因。保留默认 Python 断言。

```powershell
$arc = (Resolve-Path ../architecture).Path
python -B -m unittest discover -s tools/performance -p 'test_*.py'
foreach ($m in 'width_cost','width_cases','stream_key','stream_fast','k1') {
    python -B tools/performance/build.py $m
    python -B tools/performance/verify.py $m --compare ../eight.jsonl --out "../$m-eight.jsonl"
    if ($m -ne 'k1') {
        python -B tools/performance/verify.py $m --budget 250 --compare ../corpus.jsonl --out "../$m-corpus.jsonl"
    }
    if ($m -in 'width_cost','width_cases','stream_key') {
        python -B tools/performance/run_requests.py $m --compare ../requests.jsonl --out "../$m-requests.jsonl"
        python -B "$arc/tools/check_search_work.py" ../requests.jsonl "../$m-requests.jsonl"
    }
}
python -B tools/performance/width_report.py ../width_cost-requests.jsonl
python -B tools/performance/width_report.py ../width_cases-requests.jsonl --cases --previous ../overlap-requests.jsonl
python -B tools/performance/width_report.py ../width_cost-requests.jsonl --request defect-f33-automaton-echo-rebound-0
python -B tools/performance/width_report.py ../width_cases-requests.jsonl --cases --request defect-f33-automaton-echo-rebound-0
python -B tools/performance/width_report.py ../width_cost-eight.jsonl --fixed
python -B tools/performance/width_report.py ../width_cases-eight.jsonl --fixed --cases
python -B tools/performance/width_report.py ../width_cost-corpus.jsonl --corpus
python -B tools/performance/width_report.py ../width_cases-corpus.jsonl --corpus --cases
$env:PYTHONPATH = "$arc/tools"
python -B tools/performance/width_model.py --cycles ../requests.jsonl ../width_cost-requests.jsonl
python -B tools/performance/width_model.py --replay ../stream_key-requests.jsonl.keys.json
# 局部门槛达标后才跑交叉计时
python -B tools/performance/paired_stream.py --compare ../requests.jsonl --out ../stream-pairs
python -B tools/performance/paired_stream.py --compare ../requests.jsonl --out ../stream-pairs --report
python -B tools/performance/verify.py ref --runtime ../upstream --budget 8000 --out ../ref-8000.jsonl
foreach ($m in 'k1','stream_fast') {
    python -B tools/performance/verify.py $m --budget 8000 --compare ../ref-8000.jsonl --out "../$m-8000.jsonl"
}
```
