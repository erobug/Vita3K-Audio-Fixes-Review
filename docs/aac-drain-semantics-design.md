# AAC drain 语义设计（任务二）

## 一、问题的精确表述

`DecoderState::has_drainable_output()` 的契约（`state.h:141-153`）：

> Whether receive() can be called again to collect more of the current packet.
> This answers whether another call is **meaningful**, not whether it will **produce anything**.

AAC 的实现（`aac.cpp:290-310`）用下式回答：

```cpp
return swr_get_delay(swr, base) > 0;
```

在项目实际链接的 libswresample 上（**实测，见第五节**），这个查询在转换上下文上**永不归零**：

```
feed 2048 @48k -> 24k : produced 1008, delay 16
flush 0 (null input)  : produced   16, delay 16   <- 尾部 16 个样本已全部交付
flush 1               : produced    0, delay 16
flush 2               : produced    0, delay 16
```

尾部 16 个样本在第一次 flush 就交完了，但 `swr_get_delay()` 报告值永久停在 16。
它是输入/输出比率的算术量，不是「还剩多少没交付」的计数。

所以「delay > 0」被当成了「下一次 receive 一定能产出 PCM」，而这两件事并不等价。

## 二、三个概念必须分开

任务单要求区分三件事。它们的正确判断方式各不相同：

| 概念 | 正确的判据 | 不能用什么 |
|:--|:--|:--|
| 1. resampler 内部是否还有滤波状态 | `swr_get_delay() > 0`（正确，但它只描述状态，不描述可交付性） | —— |
| 2. 本次调用是否还能向 guest 交付 PCM | **上一次 drain 是否产出过样本**（实测得到） | delay > 0 |
| 3. 输入帧是否已消费、是否还有后续输入 | `frame_feedable`（已有，正确） | —— |

关键洞察：**概念 1 不能推出概念 2**。delay 是「输入侧还欠输出侧多少」的算术量，
即使所有可交付样本都交完了，这个量也可能非零（滤波器的固定残余）。

概念 2 只能靠**观测上一次 drain 的结果**得到，不能靠推算。

## 三、状态机

### 现有状态

| 字段 | 含义 | 当前位置 |
|:--|:--|:--|
| `frame_feedable` | 当前帧还没喂给 resampler | `state.h:437` |
| `progress_count` | receive() 真正改变过状态的次数（单调递增） | `state.h:190` |
| `resampler_broken` | 重建失败，解码器不可用 | `state.h:461` |

### 新增状态

```cpp
/**
 * @brief Whether the last drain attempt produced nothing, so another one would produce nothing too.
 *
 * swr_get_delay() reports a fixed residual on a converting context -- for 48 kHz to 24 kHz it settles
 * at 16 and stays there even after every sample it represents has been handed out. A nonzero delay
 * therefore cannot answer "would receive() deliver more"; only the previous answer can.
 */
bool drain_exhausted = false;
```

### 转换

| 事件 | `drain_exhausted` | 动作 |
|:--|:--|:--|
| 构造 / flush() | `false` | 新流，尚未试过 drain |
| `send()` 成功产出帧 | `false` | 新帧进来，重新有活可干 |
| `receive()` 产出 `produced > 0` | `false` | 刚交付了样本，可能还有 |
| `receive()` 走了 drain 路径且 `produced == 0` | `true` | **观测到**空 drain，这个结论才成立 |
| `receive()` 走了 drain 路径且产出 0，但那是因为 `fits == 0`（容量不足） | **不变** | 没容量不算「试过了」 |

最后一条是必须的：容量不足时 `swr_convert` 根本没被调用，什么也没观测到，
不能据此宣布 drain 结束——否则会永久卡住不可恢复。

### `has_drainable_output()` 的新实现

```cpp
bool AacDecoderState::has_drainable_output() const {
    if (frame_feedable)
        return true;          // 概念 3：当前帧还没喂，确实有活可干
    if (!swr)
        return false;
    if (resampler_broken)
        return false;
    // 概念 1 只用来判断"是否存在任何延迟状态"，不直接回答概念 2。
    // 已经观测到空 drain 时，delay 的非零值不再具有"还有东西可交"的含义。
    if (drain_exhausted)
        return false;
    const int base = out_sample_rate > 0 ? out_sample_rate : 48000;
    return swr_get_delay(swr, base) > 0;
}
```

**这一改动让停滞自动消失**：第一次 drain 写出 0 → `drain_exhausted = true` →
`has_drainable_output()` 变 false → 调用方的 pre-send drain 不会 break，
正常走到消费 ES 的分支 → 下一帧进来 → `send()` 清 `drain_exhausted` → 循环恢复。

## 四、为什么这样修正而不做别的

| 备选方案 | 为什么不用 |
|:--|:--|
| 把 delay 阈值调小（如 `> 16`） | 魔数，换个采样率就失效；任务单明令禁止"替换成另一个未经验证的估算值" |
| 让 drain 循环无条件继续 send | 任务单明令禁止；会造成 PCM 积压无限增长 |
| 用自己的估算器预测可交付样本数 | 同上，无法证明正确 |
| 每次 receive 都试一次 `swr_convert` 看返回值 | **等价于本方案**，但每次都会多一次调用；本方案把结果记住 |
| 在 `SceAudiodecUser.cpp` 里改控制流 | 症状在调用方，病因在查询语义。改调用方会让 ATRAC9/MP3 也受影响 |

本方案的本质：**把一个预测换成一个观测**。这是唯一能证明正确的做法，
因为没有任何算术式能替代"问一次 resampler 要东西，看它给不给"。

## 五、证据分级

| 结论 | 证据来源 | 强度 |
|:--|:--|:--|
| 项目链接 swresample 5.3.100 / avutil 59.39.100 | `version_major.h` + `swresample_version()` 运行时调用一致 | 直接证据 |
| 转换上下文 delay 永不归零 | 用**项目自己的** `swresample.lib` + `swresample-5.dll` 实测 | 直接证据 |
| 非转换上下文 delay 恒为 0 | 同上 | 直接证据 |
| 历史控制流会因该查询而 stall | 重放 `0de85c93` 的真实代码路径 | 代码级证据，非实机 |
| 本修复消除 stall | A 组测试（8 个连续包） | **直接证据（resampler 层）**：旧查询只消费 1 包，修复后消费 8 包 |
| 交付的 PCM 与独立参考逐样本相同 | A/B/C 三组的 `compare_pcm` | **直接证据**：`max_diff == 0` |
| 容量不足不会误标 drain 结束 | B 组 1-byte 用例 | **直接证据**：`drain_exhausted` 前后一致 |
| 实机语音速度恢复正常 | —— | **未测**，无任何硬件证据 |

## 六、待测清单（对应任务单三.A–D）

- **A. 连续输入**：连续 8 个 2048 帧，48k→24k。要求 ES 每次都消费，且交付的 PCM 与独立参考
  **逐样本**相同（不是只比数量）。✅ 通过，`max_diff == 0`。
- **B. 输出容量受限**：1 byte（不足一帧）后恢复，同一实例继续。要求不丢缓冲、不误标 drain 结束、
  恢复后仍能交付并与参考逐样本相同、能继续转换新输入。✅ 通过。
- **C. End-of-stream**：区分正常 drain 与真正的流结束 flush。要求尾部交付、不重复不丢失、
  取完能稳定结束、非零 delay 不导致无限 drain、完整流与参考逐样本相同。✅ 通过。
- **D. 回归**：保留既有 26 个 suite，尤其 AAC-LC / SBR / 容量 / drain。✅ 通过。

## 六之一、参考基准的独立性边界（R41 补充）

R41 返工发现一个必须写明的约束：**`swr_convert(NULL, 0)` 会推动滤波器状态**，
所以「中途 drain 过的流」与「从未 drain 过的流」不是同一信号 ——
在样本总数相同（8192）的情况下，两者的 `max_diff` 达到 7368。

因此「独立参考」的独立性是有限的：它独立于被测**逻辑**（不经过
`has_drainable_output()`、不经过 drain 状态机），但**不独立于被测调用模式**。
参考实现必须按受测路径实际产生的调用模式（是否中途 drain、是否 EOS flush）来建立，
否则比较的是两个不同的信号，失败会被误判成被测代码有问题。

这是 R41 那一次 `max_diff=7368` 失败的真实根因，记录在此以免重犯。

## 七、明确不做的事

- 不改 `DecoderQuery::SAMPLE_RATE` 的报告策略（任务单明令）。
- 不改 AAC 声道策略。
- 不推送 upstream PR #4577。
- 不关闭 CodeRabbit 的 Major 讨论。
- 不做无关重构。
