# PR #4577 AAC Sample Rate Major — 根因调查与修复验证

按桌面任务单 `major.md` 的四项任务逐条执行。结论先行。

---

## 当前结论

**任务 A：原回退依据不成立。** `aa640f8e` 记录的失败机制是推断（原文用词 "The likely mechanism"），
从未被诊断输出验证过；当时的诊断日志没有被保留。该机制在实测的 SBR 方向上**无法复现**，
因为它是反方向（上转换）才成立的机制。

**任务 B：SBR 输出语义已实测确认。** 2048 是**每声道帧数**，不是跨声道总数。
48000 Hz 下 42.67 ms；把它当作 24000 Hz 读才会得到 85.33 ms，比值精确为 2。
转换到声明速率后首调用输出 **1008 帧**（不是 1024），差额是 swr 滤波器延迟，后续 receive 补齐。

**任务 C：对照实验完成。** 当前实现（A）与 R33 实现（B）都能交付，B 输出**更少**帧，
预算充裕。真正差异是交付形态：A 一次交完（保留 0 帧），B 需要 drain（保留 1040 帧）。

**任务 D：不提交生产代码修复。** 原失败机制未解释，任务单条件不满足。**#4577 该 Major 保持 Open。**

---

## 任务 A：重建原回退依据

### A1. 原始代码与提交记录

| 提交 | 时间 | 内容 |
|---|---|---|
| `0de85c93` | 2026-12-11 18:57:56 | 启用转换：`input_rate = in_rate > 0 ? in_rate : out_sample_rate`，输出侧钉声明速率 |
| `aa640f8e` | 2026-12-11 19:50:19 | 回退：`configure_resampler(in_channels)` 去掉 rate 参数 |

两提交相隔 **53 分钟**，中间无其他提交。回退同时保留了两项无关修复（ATRAC9 flush 失效、
多 slot drain）、并新增了每流诊断日志。

### A2. 当时的记录写了什么

`aa640f8e` 提交信息原文关键句：

> "The **likely** mechanism is the direction I did not consider: the decoder can report a LOWER
> rate than the guest declared, and converting that up doubles the sample count past the PCM
> budget the guest sized from its declaration, so nothing is delivered at all."

`_msg_r34.txt`（当时的对外说明）同一句：

> "Voice was silent in game with the R33 build. The conversion assumed the decoder reports a
> higher rate than the guest declared (SBR doubling); **the other direction is an upconversion**,
> which doubles the sample count past the PCM budget…"

两处都用 "likely" / "the other direction is" 的**推理**语气，没有一处引用日志、计数器或
断点输出。这是**推断，不是诊断结论**。

### A3. 失败日志是否存在

**不存在。** 检索结果：

- 该时期（`2026-12-11 18:30–20:30`）留存文件只有构建日志（`R33*_build.log`、`R34*_build.log`）
  与测试脚本输出，**没有一次 PCSG01124 的实机音频运行日志**。
- 桌面上现存带 AAC 记录的日志全部来自**诊断包 `4610-2972dfd9`（2026-12-11 19:5x 之后）**，
  即回退**之后**的构建，日志行是回退时新增的。
- `vita3k-4336-3fd29280`（上游版本）只有解密阶段记录，无音频运行。
- `2026-11-16-04-26-21/` 下的历史日志时间戳为 11 月，早于本轮，AAC 命中均为无关字符串。

**因此原失败现场无法复现，且当时没有仪器化观测支持。**

### A4. PCM budget 公式及其输入

```
SceAudiodecUser.cpp:118   SCE_AUDIODEC_AAC_MAX_PCM_SIZE = KiB(2) = 2048 bytes
SceAudiodecUser.cpp:226   ctrl->pcm_size_max = info.channels * SCE_AUDIODEC_AAC_MAX_PCM_SIZE;
                          if (info.is_sbr) ctrl->pcm_size_max *= 2;
aac.cpp:318               bytes_per_frame = sizeof(int16_t) * out_channels
aac.cpp:348               fits = output_capacity / bytes_per_frame     (output_capacity = pcm_size_max)
```

对实测 SBR 流（声明 1ch、`is_sbr = 1`）：

```
budget = 1 * 2048 * 2 = 4096 bytes
fits   = 4096 / (2 * 1) = 2048 输出帧
```

**关键**：`fits` 以**输出侧声明布局（1ch）的帧**计，不以解码器布局（2ch）计。
这个单位差异正是回退推理出错的地方——它把 8192 字节的帧与 4096 字节的预算直接对比，
得出「2 倍超支」，而实际的 `fits` 是 2048 帧，业务上一帧恰好 2048 帧。

### A5. 失败发生在哪一层

无法确定。回退时代码里**没有任何日志**能区分：

1. 容量检查（`fits == 0` → 不转换）；2. 转换失败（`LOG_WARN("AAC resample failed")`，回退前无条件记录）；
3. 输出长度计算；4. 播放接口。

其中第 2 项在当时**会打日志**（`swr_convert` 返回负值即 `LOG_WARN`），而现存的诊断包日志里
**没有一条 `AAC resample failed`**，也没有 `AAC receive called without a usable resampler`。
这不等于失败没发生（回退后重新构建过），但确实没有任何证据指向转换本身报错。

### A6. 明确标记

> **原失败机制未复现。** 该机制（上转换使帧数超出预算）在实验室里确实能构造出来
> （见任务 C），但实测的 SBR 流走的是**反方向**，在反方向上它不成立。
> 因此 `aa640f8e` 的理由不得再作为已证实事实引用。

---

## 任务 B：SBR 输出语义

新增 `tests/sbr_semantics_test.cpp`（9 断言，直接对 libswresample 实测，非推理）。

### B1. 声明 24000Hz/1ch 与解码 48000Hz/2ch 的关系

SBR（HE-AAC）的 SBR 扩展把核心 24 kHz 重建为 48 kHz，并把单声道重建为立体声。
日志 67 次 `is_adts: 0, is_sbr: 1` 与 67 次 SBR 解码独立吻合。**两个维度都翻倍**。

### B2. 2048 是每声道数还是总数

**每声道帧数。** 实测：2ch FLTP @48000 输入 2048 帧 → 输出 2048 帧（`swr_convert` 的
`out_count` 以帧计，每帧含全部声道）。同样的输入转 2ch 输出仍是 2048 帧，
证明该计数与声道数无关。

### B3. 实际帧时长

| 读法 | 时长 |
|---|---|
| 2048 帧 @ 48000 Hz | **42.6667 ms**（正确） |
| 2048 帧 @ 24000 Hz | 85.3333 ms（误读） |
| 比值 | **精确 2.0000** |

CodeRabbit 的算术无误：把 2048 帧按 24 kHz 解读，时长就是翻倍。

### B4. 转换到目标格式应采用的参数

输入：解码器实报布局与速率（`frame->sample_rate`、`frame->ch_layout.nb_channels`）；
输出：guest 声明的布局与速率。声道降混由 swr 完成，**不改变帧数**——帧数只受速率影响。

### B5. 转换前后 PCM 字节数与 buffer 上限

| 实现 | 输出帧 | 字节 | 预算 4096 B |
|---|---|---|---|
| A 当前（48k→48k 假直通） | 2048 | 4096 | 恰好用满 |
| B R33（48k→24k 转换） | 1008（首调用） | 2016 | 余一半 |

**B 的输出比 A 小，不是大。** 这是任务 C 的起点。

### B6. 发现的新事实

转换后首调用输出 **1008** 帧而非 1024。差额 16 帧是 swresample 多相滤波器的固有延迟，
留在 context 里由后续 `receive()` 排出。这不是 bug，但改变了交付形态（见 C3）。

---

## 任务 C：对照实验

新增 `tests/sbr_revert_repro_test.cpp`（11 断言），用与 `receive()` 相同的容量算术驱动三种配置。
以 PCSG01124 的 SBR 流为对象（2ch@48000、2048 帧 → 1ch@24000、预算 4096 B），
并保留 48000/1ch/1024 帧那条非 SBR 流作为边界案例（任务单要求）。

### C1. 三种配置的解码参数与输出

| 配置 | in_rate | out_rate | 首调用输出帧 | 相对预算 2048 |
|---|---|---|---|---|
| A 当前未转换 | 24000（假的） | 24000 | **2048** | 恰好用满，零余量 |
| B `aa640f8e` 回退前 | 48000（真实） | 24000 | **1008** | 余一半，充裕 |
| C 候选（容量按输出速率） | 48000 | 24000 | 1008 | 同上 |

### C2. 回退所述机制的直接检验

回退的机制需要 `decoder_rate < declared_rate`（上转换）。实测的 SBR 方向是
`48000 > 24000`（下转换）。实验室里把反方向构造出来确实能复现该机制：

```
上转换 1ch @24000，1024 帧 → 1ch @48000
给足容量：产出 2016 帧（确实接近翻倍）
给 2048 B 预算（容量 1024 帧）：被截到 1024 帧，超出部分丢失
```

**机制是真的，但方向不对。** 实测的 37 条 PCSG01124 SBR 流全部是下转换，
在该方向上 B 的帧数**减半**且预算充裕。因此该机制不能解释 B 的静音。

### C3. 三种配置的真实差异

| 配置 | 保留在 context 的帧 | 交付形态 |
|---|---|---|
| A | **0** | 一次 receive 交完 |
| B | **1040** | 需两次以上 receive |

这是 A 与 B 之间唯一实测到的交付差异：**B 的音频跨多次 `receive()` 到达**。
是否致命取决于 guest 的 drain 循环——而这恰是 review thread 里仍未确立的那一半。

### C4. 对照表（任务单要求记录的项目）

| 项目 | A 当前 | B 回退前 | C 候选 |
|---|---|---|---|
| 解码参数 | 2ch@48000/2048 | 同 | 同 |
| 转换参数 | 24000→24000 | 48000→24000 | 48000→24000 |
| 输出大小（首调用） | 2048 帧 / 4096 B | 1008 帧 / 2016 B | 1008 帧 / 2016 B |
| 帧时长（正确读法） | 42.67 ms | 42.00 ms | 42.00 ms |
| 帧时长（按声明速率读） | 85.33 ms（错） | 42.00 ms（对） | 42.00 ms（对） |
| 播放速度 | **半速**（若 guest 按声明速率播放） | 正常 | 正常 |
| 实际播放时长 | 未测 | 未测 | 未测 |
| 听感 | R33 前正常，R33 静音，回退后正常 | **静音** | 未构建 |

**「未测」是诚实的**：任务单禁止用模型测试冒充实机验证，本轮没有构建 C 候选，
也没有做新的实机试听。

---

## 任务 D：修复决策

任务单规定了四个条件，逐条对照：

| 条件 | 状态 | 说明 |
|---|---|---|
| 原失败机制已解释，或已证明原实现存在其他实际缺陷 | **不满足** | A6 已标记「未复现」；C3 找到了一个候选（交付形态），但未证明它会致静音 |
| 新方案采样数、时长、PCM 容量计算一致 | 部分满足 | B/C 三者算术一致（B、C5），但 C3 的交付形态差异未纳入 |
| 测试覆盖 SBR / 非 SBR、不同声道数、采样率 | **满足** | 三个新 suite 覆盖 1ch/2ch、24k/48k、SBR/非 SBR |
| 实机播放验证通过 | **不满足** | 未构建候选，未试听 |

**结论：不提交生产代码修复。#4577 该 Major 保持 Open。**

任务单明确要求：「如果根因仍未确定，保持 #4577 Major Open，不得为了关闭 Major 而提交
未经验证的转换逻辑。」本轮严格遵守，`pr-a-aac` 分支 HEAD 仍是 `c501be38`，未改动任何生产代码。

### 下一步唯一有意义的动作

C3 给出的候选假设——**B 把音频拆到多次 receive，A 一次交完**——是可检验的。
检验方法：在 B 的配置下，检查 guest 在一次 `sceAudiodecDecode` 调用里对同一 slot
重复调用 `receive()` 的次数，以及它在拿到 0 帧时的行为。这是 guest 侧代码分析，
不需要新硬件。若 guest 只在收到 0 帧时停止，B 应能工作；若 guest 只调一次就放弃，
静音就有了解释。**这是本轮诚实的收尾点，而不是又一个猜测。**

---

## 约束遵守

- 未修改与 AAC 无关的 C44 生产代码；
- 未覆盖或改写历史回退记录（`aa640f8e` / `_msg_r34.txt` 原文保留，仅在本文中标注其为推断）；
- 模型测试未冒充生产集成测试（每份测试文件头部与输出尾部都有显式声明）；
- 编译通过未冒充实机播放验证（C4 表内「未测」明确标注）；
- 未推送 upstream、未关闭 PR 或 review thread。

## 产物清单

| 文件 | 断言 | 性质 |
|---|---|---|
| `tests/aac_duration_test.cpp` | 5 | 真实 AAC-LC 解码（FFmpeg） |
| `tests/sbr_duration_model.c` | 9 | 纯算术模型 |
| `tests/aac_sbr_observed_test.c` | 13 | 实机日志数据 |
| `tests/sbr_semantics_test.cpp` | 9 | 对 libswresample 实测 |
| `tests/sbr_revert_repro_test.cpp` | 11 | 三配置对照实测 |

合计 47 条新断言，583 条总数，24 个 suite，全部通过。
