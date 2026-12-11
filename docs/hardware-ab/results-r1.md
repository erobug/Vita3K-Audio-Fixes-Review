# 第一轮实机 A/B 结果（PCSG01124）

对应 `major.md` §四、§六。**用户操作的实机测试，主 Agent 只做日志分析，未参与听感判断。**

## 一、会话事实

| 项 | A 组 | B 组 |
|:--|:--|:--|
| 构建标识（日志首行自带） | `4615-cd268128-erobug/ab-base` | `4616-c5f26ffb-erobug/ab-cand` |
| exe SHA-256 | `56f1a820…23ea3d` | `dec5aa84…b8ef92` |
| 标题 | 金色のコルダ２ff フォルテッシモ（PCSG01124） | 同左 |
| 会话时间 | 07:09:08 – 07:10:58 | 07:11:03 – 07:12:41 |
| 日志级别 | trace | trace |
| AAC 解码会话数 | 12 | 11 |
| `AAC recv` 行数 | 1,289 | 1,128 |
| `AAC resample failed` | 0 | 0 |
| `without a usable resampler` | 0 | 0 |

标题与构建标识均正确，两组配置对等。

## 二、用户听感结论

**两组均为正常速度，没有半速，没有停声。**

## 三、日志证据

### 1. 解码路径完全相同

两组全部 12 / 11 条 `AAC stream:` 行完全一致：

```
AAC stream: declared 24000 Hz / 1 ch, decoder reports 48000 Hz / 2 ch, 2048 samples/frame.
```

即 SBR 路径确实生效（解码器上报 48 kHz / 2 ch）。

### 2. resampler 从未做重采样

| 指标 | A 组 | B 组 |
|:--|--:|--:|
| `produced` 取值 | 全部 2048 | 全部 2048 |
| `frames` 取值 | 全部 2048 | 全部 2048 |
| `fits` 取值 | 全部 2048 | 全部 2048 |
| `delay=0` 出现次数 | **1289 / 1289（100%）** | **1128 / 1128（100%）** |
| `drainable=1` 出现次数 | **0** | **0** |

`produced == frames` 说明输入输出 1:1，swr 只做格式与声道转换，**不做采样率转换**，
因此 `swr_get_delay()` 恒为 0。

### 3. 无中途断流

逐段统计相邻 `receive()` 的时间间隔：

| | A 组 | B 组 |
|:--|:--|:--|
| 最大间隔 | 0.060 s | 0.058 s |
| 间隔 > 1 s 的次数 | **0** | **0** |
| 判定为中途断流的段数 | **0 / 12** | **0 / 11** |

### 4. 逐段对比：第 3 段起逐项相同

| 段 | A：调用/样本/时长 | B：调用/样本/时长 |
|:--|:--|:--|
| 1 | 71 / 145,408 / 2.69 s | 68 / 139,264 / 2.57 s |
| 2 | 51 / 104,448 / 1.83 s | 57 / 116,736 / 2.11 s |
| 3 | 85 / 174,080 / 3.28 s | 85 / 174,080 / 3.28 s |
| 4 | 83 / 169,984 / 3.20 s | 83 / 169,984 / 3.21 s |
| 5 | 167 / 342,016 / 6.79 s | 167 / 342,016 / 6.79 s |
| 6 | 170 / 348,160 / 6.91 s | 170 / 348,160 / 6.91 s |
| 7 | 56 / 114,688 / 2.05 s | 56 / 114,688 / 2.06 s |
| 8 | 114 / 233,472 / 4.53 s | 114 / 233,472 / 4.54 s |
| 9 | 163 / 333,824 / 6.61 s | 163 / 333,824 / 6.62 s |
| 10 | 114 / 233,472 / 4.52 s | 114 / 233,472 / 4.53 s |
| 11 | 51 / 104,448 / 1.84 s | 51 / 104,448 / 1.83 s |
| 12 | 164 / 335,872 / 6.66 s | —（A 多跑一段） |

第 3 段起两组逐项相同，与用户「从第三句开始完全一样」的听感吻合。
第 1、2 段的细微差别属于启动阶段交互时序抖动，不是代码差异。

## 四、为什么两组必然相同

`out_sample_rate` 取自构造参数（guest 声明的 24000），而 `configure_resampler()` 里：

```cpp
const int input_rate = out_sample_rate;      // 输入侧也用声明值
swr_alloc_set_opts2(&fresh,
    &out_layout, AV_SAMPLE_FMT_S16, out_sample_rate,
    &in_layout,  AV_SAMPLE_FMT_FLTP, input_rate, 0, nullptr);
```

输入输出两侧都钉在声明速率上，swr 成为**非转换上下文**，`swr_get_delay()` 恒为 0。

同一函数里的代码注释已经写明了这一设计的意图：

> Keeping the rate pinned on both sides avoids that because a non-converting context reports a
> delay of zero throughout — that is why this arrangement works, not the budget argument.
>
> Restoring the conversion therefore needs `has_drainable_output()` reworked to answer
> "would receive() deliver anything", which a nonzero delay cannot answer.
> **Until that is done and verified, the declared rate stays on both sides.**

因此：

- `has_drainable_output()` 在 A 组恒为 `delay > 0` = false；
- B 组多出的 `drain_exhausted` 判据只在「已观测到空 drain」时才起作用，而空 drain 需要
  先有 `delay > 0`，同样不成立；
- 调用方的 drain 循环在两组中**一次都没有执行**。

所以「两组听感一致」不是巧合，是这套构造下的必然结果。

## 五、结论（严格按 §六 边界）

1. **A 组（不含 drain 候选）已经正常速度、无停声、无断流。**
   按 §六 第二条，只能记录为「当前组合下无法复现」，
   **不得**写成「AAC drain 修复已得到实机验证」。

2. **本组实验无法评估 drain 候选的增量效果**，因为该补丁的触发条件
   （`delay > 0` 的空 drain）在本标题的 AAC 路径上一次都没有出现。
   `drainable=1` 计数为 0 是这一点的直接证据。

3. **半速症状在当前基线（NGS 补丁 + codec 系列）下已不可复现。**
   使速度恢复正常的是「把输入输出速率同时钉在声明值」这一 PR A 内的绕开措施，
   不是 drain 候选补丁。drain 候选按代码注释的定位是**为将来恢复速率转换做的前置准备**，
   本身不改变可观测行为。

## 六、对 PR #4577 的含义

### 6.1 先澄清一个事实：drain 候选从来没有进过 PR #4577

这是查证过的，不是推测：

```
origin/pr-a-aac = c501be38        # PR #4577 的实际远端头
98f79f4d 在 origin/pr-a-aac 上   = NO
98f79f4d 的远端分支引用           = 0 个
```

drain 候选 `98f79f4d` 是本地实验提交（`exp-aac-drain`），**从未推送**。
因此「从 PR #4577 撤下 drain 候选」在上游是**零操作** —— 正确做法就是**不加进去**。

这也意味着本轮的结论不需要对 PR 做任何修改，与 `major.md` §六「不更新或关闭 PR #4577」完全一致。

### 6.2 实测基线 vs PR 当前头

| | 提交 | 说明 |
|:--|:--|:--|
| PR #4577 远端头 | `c501be38` | `codec: scope the AAC stream diagnostic to the decoder, not the process` |
| 本轮实测基线 | `9a6f4ed1` | 比 PR 头超前 2 个提交 |

两者相差 2 个提交：

- `0fa19235` `codec: record the AAC revert's reason as unverified, because it is`
- `9a6f4ed1` `codec: name the actual reason the AAC conversion was reverted`

**这两个提交是纯注释改动**：`aac.cpp` 17 增 5 删，全部在 `//` 注释行内，无任何可执行逻辑变化。
因此本轮的实机结果**同样适用于 PR 当前的 `c501be38`**，不存在「测的不是 PR 代码」的问题。

### 6.3 对 drain 候选的处置建议：撤下（不加进 PR）

理由：

1. 它在真实标题上**不会被执行**。只要 `configure_resampler()` 继续把两侧速率钉在一起，
   `delay` 恒为 0，`drain_exhausted` 分支永远不满足。本轮 `drainable=1` 计数为 0 是直接证据。
2. 实机证明有效的是「速率钉住」这个 PR A 内已有的绕开措施，**不是** drain 候选。
3. 作为「恢复速率转换的前置准备」，它缺少配套改动就无法验证，属于未完成的设计，
   不符合 PR 的可审查标准。
4. 它是本地实验提交，不加进 PR 不需要任何上游操作，风险为零。

**如果将来要恢复速率转换**，那时再把 drain 候选和恢复改动作为一个整体提出来，
并重新做 A/B 实机验证（因为该路径正是当初导致停声的路径，必须重新确认速度与连续性）。

## 七、本轮的证据边界

- 只测了 PCSG01124，只测了 1 次 / 组（原计划 3 次），只覆盖 12 段对白。
- 听感结论来自用户，主 Agent 只分析日志。
- 未测 PCSH00275、PCSG00992。
- 不能由本轮推出「drain 补丁有害」或「drain 补丁有效」——它根本没有被执行。

## 八、证据与复现

本报告的每条数字都可从原始日志重新算出，不需要采信结论。

### 原始日志

| 文件 | 大小 | SHA-256 |
|:--|--:|:--|
| `logs/A.log` | 299,029 B | `58949cc76e9c4da4b6d2caca7908f17c1390e9029b9659fc92ae23bc4f320f86` |
| `logs/B.log` | 271,143 B | `ea145a8ad7c578e3709845b599725974f118850edf604c04144452d305d72744` |

两份都是完整会话（首行 `config::init_config`，末行 `App session phase: Stopping -> Idle`），未截断。
已扫描，不含凭据类内容。

### 复现命令

```bash
python tools/hardware-ab/analyse-ab-logs.py docs/hardware-ab/logs/A.log docs/hardware-ab/logs/B.log
```

脚本输出：构建标识、`AAC stream` 配置、五个字段的取值分布、逐段会话表、
断流判定、采样完整性提示，以及 A/B 逐段对比。

### 脚本自行打印的关键判据

```
A: build 0.2.1 4615-cd268128-erobug/ab-base
   produced==frames==fits on every call   True
   calls with delay > 0                   0
   calls with drainable == 1              0
   sessions judged stalled (max gap > 2 s)   0
   sampling_caveat  no - every session was logged call by call

B: build 0.2.1 4616-c5f26ffb-erobug/ab-cand
   produced==frames==fits on every call   True
   calls with delay > 0                   0
   calls with drainable == 1              0
   sessions judged stalled (max gap > 2 s)   0
   sampling_caveat  no - every session was logged call by call

sessions identical in calls and samples: 9
```

`sampling_caveat` 为 `no` 很关键：诊断日志在每段会话的前 1000 次调用逐条输出，
之后只按每 32 个 progress 采样一次。本轮最长会话只有 170 次调用，
**所有调用都被逐条记录**，所以统计的是全集而不是抽样。

`sessions identical in calls and samples: 9` 即第 3–11 段完全一致 —— 与听感结论对应。

### 一个容易搞错的地方

不能按 `stream=` 指针分组。解码器在每句对白之间被释放，地址会被复用，
按指针分组会把不同解码器合并，`progress` 看起来还会倒退。
脚本按「指针变化 或 progress 重置」切分会话，这才是新解码器的真实分界。
本报告所有逐段数据都基于这个切分。
