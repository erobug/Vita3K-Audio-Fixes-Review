# 修订记录

本文件记录每一轮审阅后的修订内容、触发原因和验证结果。

**格式：** 每轮一节，倒序排列（最新在上）。每节包含：触发原因 → 逐项修复 → 验证结果 → 遗留问题。

---

## 第三轮（2026-12-09）

**触发：** R2 复审提出四项阻断问题（两项 P0，两项 P1）。

### A1 (P0) — drain 进展判断会在空调用上死循环

**复审指出：**

> 计数器只要 `swr_convert()` 成功就自增，包括无输入帧、无积压、返回 0 的空调用。调用方看到"进展"，但没有任何输出推进游标 —— 循环会在该空调用上永久打转。

**同时指出的第二点：**

> `can_drain` 只在循环外采样一次，首轮消费帧之后 resampler 才开始报告积压，采样值描述的已是过期状态。

**修复：**

1. 计数器只计真实变化：
   ```cpp
   const bool consumed_input = has_frame;
   if (has_frame) frame_feedable = false;
   produced = converted;
   if (consumed_input || produced > 0)
       progress_count++;
   ```

2. 调用方首轮无条件执行，之后每轮重查：
   ```cpp
   for (bool first = true;; first = false) {
       if (!first && !decoder->has_drainable_output())
           break;
       ...
       if (!decoder->has_drainable_output())
           break;
   }
   ```

**代码位置：** `aac.cpp`、`SceAudiodecUser.cpp`

---

### A2 (P0) — 容量不足仍报完整样本数

**复审指出：**

> ATRAC9 与 MP3 在容量不足时跳过 `memcpy`，却仍把完整 `samples` 报给调用方。调用方按此推进输出指针，跨过了从未写入的字节。
> 更严重的是 MP3：`avcodec_receive_frame()` 已经取走帧，帧被消费却送不出去。

**修复：**

| Decoder | 改动 |
|---|---|
| ATRAC9 | 装不下则 `samples = 0`，不递增 `progress_count` |
| MP3 | **取帧前**按最大帧长预检：`1152 × channels × bytes_per_sample` |

**MP3 的预检为什么必须在取帧前：** `avcodec_receive_frame()` 一旦返回，帧就不再属于解码器，无法"塞回去"。所以只能在取之前判断容量够不够。

**代码位置：** `atrac9.cpp`、`mp3.cpp`

---

### A4 (P1) — 重建失败后没有固定错误状态

**复审指出：**

> 布局变更导致重建失败时，不能继续使用旧 context —— 它的输入布局与新帧不匹配。必须有固定、可观察的错误状态。

**原实现的问题：**

```cpp
// 保留旧 context 继续用
LOG_WARN_ONCE("AAC layout changed to {}; resampler stays at {}.", ...);
```

旧 context 的输入布局与新帧不匹配，要么读错平面，要么静音。而且 `frame_feedable` 仍为 true，下一轮会用不兼容的 context 转换。

**修复：** 新增 `resampler_broken` 状态：

| 接口 | 行为 |
|---|---|
| `send()` | 拒绝后续包，返回 false |
| `receive()` | 报 0 samples，不递增计数器 |
| `flush()` | 重建成功则清除标志 |

**代码位置：** `state.h`（成员）、`aac.cpp`（send/receive/flush）

---

### C2 (P0) — side-table 生命周期未真正关闭

**复审指出：**

> 只延长 mutex 的生命周期，对 `datas` / `patch_table` 返回的引用毫无帮助。per-voice 锁不足以保护：teardown 不取它，也不会等它。

**R2 的不足（我接受这个判断）：** R2 只把 `Voice::mutex()` 改成返回 `shared_ptr`，解决了 mutex 本身的所有权。但 `Voice::datas()` / `Rack::patch_table_for()` 返回的是**指向 map 元素的引用**，会被 `release_host_state()` erase。

**修复：用锁序同步，而非所有权重构。**

teardown 已在 `voice_scheduler().mutex` 保护下运行。让所有访问这些表的导出也先取同一把锁：

```cpp
static std::unique_lock<std::recursive_mutex> lock_ngs_for_voice(ngs::Voice *voice) {
    return std::unique_lock<std::recursive_mutex>(
        voice->rack->system->voice_scheduler().mutex);
}
```

**覆盖原先只取 per-voice 锁的 4 个入口：** `sceNgsVoiceGetInfo`、`sceNgsVoiceInit`、`sceNgsVoiceSetParamsBlock`、`sceNgsVoiceSetPreset`。

**锁序：scheduler 先，voice 后**，与 `VoiceScheduler::update()` 一致，不会死锁。

**同时删除 `Voice::find_mutex()`** —— 无调用点，且又是一种"交出无所有者裸指针"的模式。

**代码位置：** `SceNgs.cpp`、`ngs.cpp`、`system.h`

---

### C4 (P1) — Envelope 零时长段污染下一段起点

**复审指出：**

> 零时长分支设 `fPosition = 0`，随后的共享块又 `fPosition += ms_per_sample`，污染了下一段的起点。
> 而且连续零时长点每个 sample 只推进一个。

**修复：** 在产出样本前循环消费所有即时点，且不碰 `fPosition`：

```cpp
bool at_rest = false;
while (!state->nReleasing) {
    const SceNgsEnvelopePoint &instant = params->envelopePoints[state->nCurrentPoint];
    if (instant.uMsecsToNextPoint > 0)
        break;
    state->fCurrentHeight = instant.fAmplitude;
    // 推进到下一个；到末尾则循环或保持
}
```

`at_rest` 标志跳过时间累加，静止状态的 `fPosition` 保持 0。

**Reverb 补充记录：** 重新调音会丢弃在响的尾音，这是**有意接受的近似**（避免一个尾音里混两种调音），已写入代码注释。

**代码位置：** `envelope.cpp`、`reverb.cpp`

---

### 第三轮的流程问题（自查）

| 问题 | 原因 | 处理 |
|---|---|---|
| **A 的构建证据来自 R2 版本** | R3 改完直接用了旧日志 | 用 `pr-a-aac`（R3）重新全量构建 |
| `can_drain` 残留 | 改造后忘了删 | 已删 |
| 中途尝试用 `can_drain` 前置判断 | 会导致非 drain decoder 首次 receive 前就 break（什么都不解码） | 立即回退，改为 `first` 标志 |

---

### 第三轮验证结果

| 状态 | 日志行数 | 编译错误 | 结果 |
|---|---|---|---|
| PR A 单独 | 248,262 | **0** | BUILD = 0 |
| PR C 单独 | 248,469 | **0** | BUILD = 0 |
| A + C 联合 | 248,469 | **0** | BUILD = 0 |

**运行验证（用户实机）：**

| 版本 | SHA-256 前缀 | 结果 |
|---|---|---|
| PR C 单独（R2 版）| `C4CE454F` | ✅ 正常启动，语音半速（基线）|
| **PR A + C（R3）** | `1B2B343C` | ✅ **一切正常** |

**确认项：** 启动正常（无 C2 锁序死锁）、语音正常（无 A1 空转、无 A2 截断）、BGM 正常（ATRAC9 容量判断未过严）、无卡顿（C2 锁开销可接受）。

---

## 第二轮（2026-12-09）

**触发：** R1 复审提出 A1/A2/A4 边界问题、C2 生命周期论证不足、C3 guest 残留容器、C4 DSP 边界行为。

### PR A

| 项 | 修复 |
|---|---|
| **A1** | 引入 `progress_count` 计数器，替代布尔值前后比较（因为 `has_drainable_output()` 是多重状态的 OR，可能前后相同而内部已变）|
| **A2** | `output_capacity` 从「只有 AAC 遵守」升级为所有音频 decoder 的硬字节契约 + `fits_output_capacity()` 辅助；ATRAC9/MP3 均遵守；**顺带修正 mp3 交错步长 bug** |
| **A3** | 审计确认 `frame_feedable` 清除时机已正确（在 `fits > 0 && converted >= 0` 内），文档同步更正 |
| **A4** | `configure_resampler` 检查 alloc/init 双返回值、失败保留旧 context；`swr == nullptr` 安全拒绝；`SAMPLE_RATE` 改报 `out_sample_rate`（原来 `CHANNELS` 报输出侧、`SAMPLE_RATE` 报输入侧，语义矛盾）|
| **A5** | 容量恢复改为 RAII `CapacityGuard`（原代码的错误返回绕过末尾恢复，泄漏给下一个驱动者）|

### PR C

| 项 | 修复 |
|---|---|
| **C1** | `Voice::patch()` 增加 `index < 0`、`subindex < 0`（保留 -1 哨兵）、表真实大小三重检查 |
| **C2** | `Voice::mutex()` 从「返回裸引用」改为「返回 `shared_ptr`」+ `VoiceLock`（R2 只做到这一步）|
| **C2 注释** | **按 C++ 标准修正错误说明**：`unordered_map` rehash **不**使引用失效，只有 `erase` 会 |
| **C3** | 用分配顺序论证 guest 对象残留容器，承认「是未使用，不是不可写」 |
| **C4** | 修复 Envelope 零时长段永久冻结、Reverb 参数更新无效 |

### 关于 rehash 的错误（我承认写错了）

R1 的代码注释写的是：

> 另一个线程插入新 key 可能 rehash 并使引用失效。

**这个说法是错的。** 权威依据：

> Rehashing invalidates iterators, changes ordering between elements, and changes which buckets elements appear in, but **does not invalidate pointers or references to elements**.
> —— [C++ 标准 draft, containers.tex](https://raw.githubusercontent.com/cplusplus/draft/af2460ab7f0773c61400d1b2ce8ec2e89ac33e68/source/containers.tex#7)

> References and pointers to either key or data stored in the container are **only invalidated by erasing that element**, even when the corresponding iterator is invalidated.
> —— [cppreference: std::unordered_map](https://en.cppreference.com/mwiki/index.php?title=cpp/container/unordered_map&oldid=80585&printable=yes)

`unordered_map` 是 node-based：rehash 只重建 bucket 数组，不搬移节点。**真实风险只有 `erase`**（即 `release_host_state()`）。

---

## 第一轮（2026-12-09）

**触发：** 初次交付后的审阅。

### PR A

| 项 | 修复 |
|---|---|
| **A1** | drain 循环加入 `has_drainable_output()` 能力门控，非 AAC decoder 默认只执行一次 receive |
| **A2** | 定义 `output_capacity` 契约（字节单位），AAC 内部换算成样本帧 |
| **A4** | `flush()` 检查 `configure_resampler` 返回值并告警；文档 §6.5 新增「失败时的行为」 |
| 文档 | `DESIGN_AAC_CAPACITY.md` §2.2 更新 `frame_feedable` 清除时机说明 |

### PR C

| 项 | 修复 |
|---|---|
| **C1** | 补 `Voice::patch()` 的 index 上界检查（原只有 `MAX_OUTPUT_PORT`，未按表实际大小） |
| **C2** | 把隐式契约写成显式注释（R1 的注释有 rehash 错误，R2 已修正）|
| **C3** | `fDryMB` / `nLoopEnd` 不再猜测语义，改为保守钳制并标注 approximate |
| **C4** | 核实只有 `reverb` 需要 `cleanup_voice_state`（唯一分配 `runtime_state` 的）|

---

## 更早期：从 V3 到 V6 的演进（摘要）

| 版本 | 内容 | 结果 |
|---|---|---|
| **V3** | NGS 核心 + DSP + `SceAudiodecUser` 的「超过上限就减半」+ `pcm.cpp` + audio pacing | 能启动，**语音半速** |
| **V4/V5** | 新增 `codec/state.h`、`aac.cpp`、`reverb.h`、`scheduler.h` —— **真正的半速修复** | 语音正常 |
| **V6** | 对齐新上游基线，拆分 PR | 本轮工作 |

**关键教训（写入 `LAUNCH_AND_TROUBLESHOOTING.md`）：**

> 崩溃「稳定复现」和「指纹一致」都**不能**证明是代码缺陷，必须先排除构建状态本身。

**曾错误地得出「纯上游也崩溃 = 上游回归」的结论** —— 实际是增量构建跨提交复用了陈旧 `.obj`。上游从来没有能跑这些游戏的版本，所以是**补丁在新上游上失效**，不是上游回归。

**另一个已回退的错误尝试：** 曾给 resampler 加采样率转换（输入用 `frame->sample_rate`），导致语音变 2 倍速。**SBR 帧到达时已经是 guest 声明的速率，swr 只负责声道数转换。** 已完整回退。