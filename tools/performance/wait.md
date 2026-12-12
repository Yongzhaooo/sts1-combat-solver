# P5-D · 第 33 层的等待与 SIMD 复核

**partial**。保持上游 f4fdeec 夹具与结构 37363d5 的求解行为。统计 v1、默认运行时、战斗状态、合法动作、路线、预算与模型消费者不变。独立的[等待时间工具](https://github.com/vey-1/sts1-combat-solver/blob/40746bf1c87b79f2a604c5c6b0933f51c59cf390/docs/performance/benchmarks.md#p5-d)负责处理时间重叠。

## 原版的等待时间

run_requests.py 的 --wait 只用于离线诊断。在 Advisor 初始化完成、请求计时开始之前包裹四个已有函数，退出时还原。逐次记录起止时间，附加在实验日志 stats.wait_events，不记录状态和卡牌。统计时扣除与任意原生调用重叠的区间。原生搜索内的 shorten 与返回后 Python 侧的逐动作、成段精简分别计时。

原版 10 个完整请求合计 100.939 秒。关键路径外 472.46 毫秒中，逐动作精简 181.34 毫秒，成段精简 56.84 毫秒，药水省略检查 1.96 毫秒，推荐函数 0.99 毫秒。第 33 层 Echo/Rebound 单瓶分支结束到双瓶分支开始相隔 173.12 毫秒，逐动作精简占 131.26 毫秒，成段精简占 33.11 毫秒。更早完成的分支可同时处理精简与其他分支的搜索。原生精简仍计入原生关键路径，该请求约 4.736 秒。

## 复核 P5-C 的变慢

固定第 33 层 Echo/Rebound，复核[四轮交叉日志](width.md)的全部十例后单列该例。每次最慢调用链依次通过索引 0、1、3，没有宽度 2048。各阶段按每轮原生最慢链求和。以下为各自四轮的中位数，彼此不能相加还原总时间。

| 秒 | K1 | stream_fast | 候选较慢轮数 |
|---|---:|---:|---:|
| 树搜索及随机模拟 | 18.223 | 19.270 | 3/4 |
| 束宽 32 | 1.139 | 1.163 | 2/4 |
| 束宽 128 | 5.132 | 5.040 | 2/4 |
| 束宽 512 | 7.763 | 8.816 | 4/4 |
| 原生精简 | 4.550 | 5.590 | 3/4 |
| 关键路径外 | 0.271 | 0.275 | 3/4 |
| 整个请求 | 36.939 | 39.796 | 4/4 |

宽度 512 是优先复核对象。旧二进制不同，连未使用该去重键的树搜索也有明显波动。额外探针确认的精简开销不能解释旧日志中数秒级的差距。

## 同一扩展交叉试验

scope_key 在进程加载扩展时读取 P5_KEY_SCOPE。wide 仅宽度 2048 用 SIMD，其余用 K1，all 全部用 SIMD。缺失或未知值拒绝加载。按线程在每次原生调用开始前清零计数，进入束搜索时设置该轮实现，退出时恢复。两组均有相同的范围选择和计数成本。按 wide、all、all、wide 顺序各启新进程，只运行该冻结请求。核对二进制、配置、预算、逐分支工作量、路线、推荐和首条指令，并逐调用检查实际分派。两轮方向不一致就保留疑点。

每次 8 次原生调用、3,424,000 次模拟、29,040,000 次推进和 24 轮束搜索相关处理，最大单次调用记账峰值 230,189,808 字节。该例没有宽度 2048，wide 在所有轮次走 K1。此处只验证范围选择对这一局的影响。

| 轮次 | wide 秒 | all 秒 | all 减 wide 秒 | 其中宽度 512 秒差 | 其中树搜索秒差 |
|---|---:|---:|---:|---:|---:|
| 1，wide 先 | 33.398 | 32.957 | −0.441 | +0.046 | −0.188 |
| 2，all 先 | 40.263 | 35.062 | −5.201 | −0.756 | −3.730 |

**决定**。没有复现 P5-C 的整例变慢。宽度 512 两轮一慢一快，第二轮总差的 3.73 秒来自不使用该键的树搜索。两轮同二进制排除了本次两组间的编译差异，但与 P5-C 相比还改变了进程内请求顺序、计数、探针和实现选择方式。未隔离系统负载，不能断言先前变慢由 SIMD 或编译布局导致，也不能认定全开稳定更快。两种范围继续留在实验分支，不改变默认构建。

## 质量与复跑

Windows x64 MSVC Release，Python 3.11.9。两种范围都对照四职业固定根 8/8 共 422 步。预算 250 的 511 个局面中，战士 7、猎人 22、机器人 61、观者 264 共 354 例 17,969 步一致。另有机器人 155、观者 2 缺观测，双方均拒绝，退出码 2。可比夹具中 wide 执行 583 个普通轮次和 3 个 SIMD 轮次，all 执行 586 个 SIMD 轮次。原版跟踪轮 10 例通过结果与工作量对照，最大单次调用记账峰值 871,390,656 字节。没有测量进程总驻留峰值、独立模型调用、跨平台或游戏实机表现。

沿用 [P5-C](width.md) 的对照及四轮日志，结构工具独立检出 40746bf。下列命令在实验仓库根运行，使用新的输出文件与目录。保持默认断言开启。预算 250 须检查拒绝清单。编译只需一次。仅在此 PowerShell 进程设置实验开关。

```powershell
$arc = (Resolve-Path ../architecture).Path
python -B -m unittest discover -s tools/performance -p 'test_*.py'
python -B tools/performance/build.py scope_key
foreach ($scope in 'wide','all') {
    $env:P5_KEY_SCOPE=$scope
    python -B tools/performance/verify.py scope_key --compare ../lab-ctrl.jsonl --out "../p5d-$scope-eight.jsonl"
    python -B tools/performance/verify.py scope_key --budget 250 --compare ../corpus-base.jsonl --out "../p5d-$scope-corpus.jsonl"
}
$env:P5_KEY_SCOPE=$null
python -B tools/performance/run_requests.py ref --wait --compare ../requests-arc.jsonl --out ../p5d-ref-wait.jsonl
python -B "$arc/tools/request_wait.py" ../requests-arc.jsonl --plain ../p5d-plain.jsonl --stats ../p5d-stats.jsonl --trace ../p5d-ref-wait.jsonl
Get-Content ../requests-arc.jsonl | Where-Object { ($_ | ConvertFrom-Json).id -eq 'defect-f33-automaton-echo-rebound-0' } | Set-Content ../p5d-echo-ctrl.jsonl -Encoding utf8NoBOM
New-Item -ItemType Directory ../p5d-echo
foreach ($i in 1,2) {
    $order = if ($i -eq 1) { 'wide','all' } else { 'all','wide' }
    foreach ($mode in $order) {
        $env:P5_KEY_SCOPE=$mode
        python -B tools/performance/run_requests.py scope_key --wait --out "../p5d-echo/$i-$mode.jsonl" --compare ../p5d-echo-ctrl.jsonl fixtures/player-replays/defect-f33-automaton-echo-rebound.json
        if ($LASTEXITCODE) { throw 'echo' }
    }
}
$env:P5_KEY_SCOPE=$null
$env:PYTHONPATH="$arc/tools"
python -B tools/performance/scope_report.py ../requests-arc.jsonl --prior ../stream-pairs
python -B tools/performance/scope_report.py ../requests-arc.jsonl --scoped ../p5d-echo
```
