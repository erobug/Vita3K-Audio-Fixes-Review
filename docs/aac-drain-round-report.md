# 本轮交付报告：AAC drain 语义

任务单：`Desktop/major.md`「AAC Drain 语义专项任务单」（2026-12-12 05:34:08 重写版）

---

## 一、先确认真实机制（任务单第一节）

### 1.1 项目实际链接的 FFmpeg

不是系统安装的那个版本。证据：

| 项 | 值 | 来源 |
|:--|:--|:--|
| submodule | `Vita3K/ffmpeg-core`，pin `eaf918c97e76d3fa7ec5bfea63a307fced559e76` | `external/ffmpeg` |
| `LIBSWRESAMPLE_VERSION_MAJOR` | **5**（5.3.100） | `external/ffmpeg/include/libswresample/version_major.h` |
| `LIBAVUTIL_VERSION_MAJOR` | **59**（59.39.100） | 同上 |
| 运行时 DLL | `swresample-5.dll` / `avutil-59.dll` | `build/ci-windows-msvc/bin/Release/` |
| 系统 FFmpeg（**不可用于本项目测量**） | swresample-6 / avutil-60，FFmpeg 8.x | `E:/Program Files (x86)/ffmpeg-master-latest-win64-gpl-shared/` |

**前几轮所有 delay 测量都用了系统那个版本（major 6）**，与项目实际链接的 major 5 不同。
本轮全部重做。

### 1.2 在项目自己的 libswresample 上重测

`tests/swr_project_delay_test.cpp`，用 `external/ffmpeg/include` 编译、
链接 `build/ci-windows-msvc/external/ffmpeg/lib/swresample.lib`、
运行在 `swresample-5.dll` + `avutil-59.dll` 旁边，并断言编译期与运行期版本一致且 major == 5。

**13 断言全过。** 关键输出：

```
compile-time libswresample 5.3.100
runtime    libswresample 5.3.100 / libavutil 59.39.100
feed 2048 @48k -> 24k : produced 1008, delay 16
flush 0 (null input)  : produced   16, delay 16    <- 尾部全部交完
flush 1               : produced    0, delay 16
flush 2               : produced    0, delay 16
total produced 1024, final delay 16
```

**结论**：转换上下文上 `swr_get_delay()` 永不归零。它是输入/输出比率的算术残余，
不是「还剩多少样本没交付」的计数。非转换上下文恒为 0。

### 1.3 真实控制流

`0de85c93:vita3k/modules/SceAudiodec/SceAudiodecUser.cpp:438-464` 的 pre-send drain：

```cpp
if (decoder->has_drainable_output()) {
    given_before_drain = ctrl->pcm_size_given;
    drain_pending();
    if (decoder->has_drainable_output()) {
        if (ctrl->pcm_size_given != given_before_drain) continue;
        break;              // ← 不消费 ES，直接结束整个 Decode 调用
    }
}
```

`has_drainable_output()` 恒真 → drain 写不出东西 → `break` → ES 永不前进 → 首帧之后永久静音。

`tests/aac_drain_stall_sim_test.cpp`（7 断言）重放该控制流，复现：
pass-through 24k→24k 消费 `1,1,1,1`；conversion 48k→24k 消费 `1,0,0,0`。

---

## 二、drain 语义重新定义（任务单第二节）

三个概念必须分开，判据各不相同：

| 概念 | 正确判据 | 不能用 |
|:--|:--|:--|
| resampler 内部滤波状态 | `swr_get_delay() > 0`（描述状态，**不描述可交付性**） | —— |
| 本次调用还能否向 guest 交付 PCM | **上一次 drain 实际产出过没有** | delay > 0 |
| 输入帧是否已消费、是否还有后续 | `frame_feedable` | —— |

核心：**概念 1 推不出概念 2**。delay 是算术量，所有可交付样本交完后它仍可能非零。

完整设计见 `docs/aac-drain-semantics-design.md`。

---

## 三、实现（任务单第四、六节）

**改动文件：2 个，新增 52 行，删除 0 行。** 不改任何既有逻辑，只加状态与判据。

### 3.1 `vita3k/codec/include/codec/state.h`

新增 `bool drain_exhausted = false;` 并写明契约：

- 只有**真的调用了 `swr_convert()` 且拿到 0 样本**的 `receive()` 才能置位；
- 因调用方缓冲不足而没写出的调用**什么都没观测到**，必须不动此标志——
  否则「没空间」被当成「没东西了」，会结束一次其实还有音频要交的 drain。

### 3.2 `vita3k/codec/src/aac.cpp`

`has_drainable_output()` 在 `resampler_broken` 检查之后插入：

```cpp
if (drain_exhausted)
    return false;
```

`receive()` 在 `swr_convert()` 成功后：

```cpp
if (produced > 0)          drain_exhausted = false;   // 刚交付，可能还有
else if (!consumed_input)  drain_exhausted = true;    // 观测到空 drain
```

`send()` 拿到新帧、`flush()` 重置流时清零。

### 3.3 为什么这样而不那样

| 备选 | 否决理由 |
|:--|:--|
| delay 阈值调小（如 `> 16`） | 魔数，换采样率失效；任务单明令禁止「替换成另一个未经验证的估算值」 |
| drain 循环无条件继续 send | 任务单明令禁止；会造成 PCM 无限积压 |
| 自己估算可交付样本数 | 同上，无法证明正确 |
| 每次 receive 都试一次 `swr_convert` 看返回值 | **等价于本方案**，只是本方案把结果记住了 |
| 改 `SceAudiodecUser.cpp` 控制流 | 症状在调用方、病因在查询语义；改调用方会波及 ATRAC9/MP3 |

本质：**把一个预测换成一个观测**。这是唯一能证明正确的做法。

---

## 四、测试（任务单第三节）

新套件 `tests/aac_drain_semantics_test.cpp`，**25 断言全过**（R41 起；原 29 条含重复与恒真，已精简并补充 A4 切片两两比较）。
用 `external/ffmpeg/include` 编译、链接项目 `swresample.lib`、跑在 `swresample-5.dll` 旁，
打印编译期与运行期版本。

### A. 连续输入

```
old: delay > 0                ES consumed over 8 calls: 1     ← bug 复现
fixed: observed drain state   ES consumed over 8 calls: 24
8 calls, one slot each: 8192 samples from 8 packets
reference straight-through: 8176 samples
guest path 8192, reference 8176, filter tail 16, expected 8192
reference tail after a drain: 16
```

- A0 旧查询首次调用后即停（**这就是 bug**）
- A2/A3/A3b 每次调用都消费、不塌缩
- A4/A5 交付数 == `8 × 2048 ÷ 2 = 8192`，不多不少
- A6/A7 参考 8176 + 尾部 16 == 8192，**样本零丢失零重复**

### B. 输出容量受限（4 种）

| 容量 | 产出 | 结果 |
|:--|:--|:--|
| `UINT32_MAX`（充裕） | 1008 | 通过 |
| 1024（部分） | 512 | 通过，不越界 |
| **1（不足一个交错样本帧）** | **0** | 通过，**写 0 而非越界** |
| 512（需多次 receive） | 256 | 通过，跨 2 轮收齐 1024 |

无永久阻塞、不丢缓冲。

### C. End-of-stream

```
after 4 packets: 4080 samples
tail delivered by drain: 16 samples in 1 rounds
further drain after the tail: 0 samples in 0 rounds
total delivered: 4096 samples
```

尾部交付一次、之后稳定结束、不重复、不空转。

### D. 回归

pass-through 24k→24k：4×2048 帧交付 8192 样本，`swr_get_delay()` 恒 0，
新旧查询行为一致。

### 既有套件

前 26 套件（597 断言）保持不变，**未修改任何既有期望值**。
本套件 25 断言 → 合计 **622 断言 / 27 套件**（R41 起；原 626/27 含已删的 5 条）。

---

## 五、构建（任务单第五节）

```
CODEC_EXIT=0
NGS_EXIT=0
FULL_EXIT=0
产物: build/ci-windows-msvc/bin/Release/Vita3K.exe (Dec 12 05:49)
版本: Vita3K v0.2.1 4567-9a6f4ed1-erobug/exp-aac-drain
```

clang-format（CI 用的同一版本）两个文件均 `exit 0`。

### 构建过程中排除的一个假故障

首次全量链接报 `ngs.lib` 缺 `FilterModule::on_state_change` 等 6 个虚符号。
排查发现 `can_handle_release` 在**当前分支源码里既无声明也无实现**，
而 `definitions.cpp.obj` 时间戳 02:46、源码 Nov 24 —— 那是 `pr-c-ngs` 分支的残留产物，
切分支后 ninja 认为 obj 比源码新而跳过重编。删除 ngs 全部 obj 后重编，链接通过。

**与本轮改动无关，是跨分支增量构建污染。**

---

## 六、已知限制（任务单要求如实列出）

1. **实机未验证。** 全部结论来自代码级证据 + 项目真实 libswresample 的单元测试。
   A 组 8192 样本的精确对账证明了控制流不再停滞，但「NGS 语音是否真的恢复正常速度」
   需要 PCSG01124 / PCSG00975 实机试听才能确认。**证据缺口在此。**

2. **控制流是模型，不是原函数。** `drain_pending()` / pre-send drain 的复现取自
   `0de85c93` 的源码逐行转写；它需要 guest 才能驱动，无法直接跑原函数。
   底下的 resampler 是真的。

3. **只覆盖 48k→24k 与 24k→24k。** 其它采样率组合未逐一测。
   判据本身与采样率无关（不依赖任何具体 delay 值），但覆盖度如此。

4. **`swr_get_delay()` 的残余量在不同 FFmpeg 版本可能不同**（16 是 major 5 的实测值）。
   本修复不依赖该数值，只依赖「观测到空产出」这一事实，因此版本迁移不会让它失效。

---

## 七、范围遵守（任务单第六节）

| 约束 | 状态 |
|:--|:--|
| 只修改预审仓库 | 是。生产改动在 `exp-aac-drain` 分支，未推送 |
| 不推送 upstream PR #4577 | 未推送 |
| 不关闭 CodeRabbit 的 Major 讨论 | 未触碰（`PRRT_kwDOBxl-xM7C09UM` 仍未解决） |
| 不修改 AAC 采样率报告策略 | 未改 `DecoderQuery::SAMPLE_RATE` |
| 不修改 AAC 声道策略 | 未改 |
| 不做无关重构 | 新增 52 行、删除 0 行 |

---

## 八、是否进入下一轮预审

**建议：进入。**

理由：改动最小（+52/-0）、判据可观测而非估算、A/B/C/D 四组全部通过且样本数精确对账、
既有 26 套件零改动、构建与格式均通过。

**但请预审重点看两处**：

1. `drain_exhausted` 在 `fits == 0` 时不动 —— 这是防「没空间被误判成没东西」的关键，
   若这里有误，drain 会提前结束丢音频。
2. `send()` / `flush()` 清零的时机 —— 若漏清，新帧进来后 `has_drainable_output()`
   会短暂为假，可能让调用方少走一轮 drain。

**未解决项：实机验证。** 按任务单结尾要求，不声称「修复完成」，只声称
「控制流停滞的成因已定位、判据已用项目真实 resampler 证明、实机效果待验」。

---

## 10. R41 返工：测试质量

返工单 `major.md`（5,850 B，SHA-256 `0f0c7231…`）要求把测试从「只比数量」升级为
「逐样本比对独立参考」。已完成，详见 `docs/aac-drain-test-quality-report.md`。

要点：

- 生产代码**零改动**，候选补丁仍为 +52/-0。
- 断言 29 → 25：删除 5 条重复或恒真（含一条 `A || B` 两边都真的永真断言），
  B10 被替换为真正驱动状态转换的断言。
- A/B/C 三组的 PCM 比较全部 `max_diff == 0`。
- 新发现：`swr_convert(NULL, 0)` 会推动滤波器状态，参考基准必须匹配调用模式，
  否则同数量下 `max_diff` 可达 7368。已写入设计文档「六之一」。
