# 测试程序

这些程序覆盖**无法从游戏内触发**的路径。R5 复审（D-3）要求这些测试可复现，所以源码和运行脚本一起提交在这里。

**重要：** 这些程序**不是**重新编译 Vita3K 的一部分，它们用**独立复制的逻辑**验证设计。原因见每节说明。

---

## 目录

```
tests/
├── README.md              本文件
├── run-ffmpeg-probe.bat   验证 bundled FFmpeg 的 MP3 输出格式
└── lifecycle_test.cpp     验证 C-1 的存活登记 / 代际戳 / teardown 门控
```

---

## 一、`run-ffmpeg-probe.bat` —— MP3 输出格式

**回答的问题：** `Mp3DecoderState` 假设每样本 2 字节（`sizeof(int16_t)`），这个假设成立吗？

**为什么需要：** 调用方按 `samples * channels * sizeof(int16_t)` 记账。如果 FFmpeg 输出 FLTP（4 字节/样本），实际写入会是记账的两倍 —— 数据错乱。

**结论（实测）：**

```
decoder: mp3
supported sample_fmts: s16p s16
before open: sample_fmt = (null)
after  open: sample_fmt = s16p  (bytes/sample = 2)
planar = 1
```

**所以：**
- bundled avcodec-61 的 mp3 解码器提供 `s16p` 和 `s16`，默认选第一个 = `s16p`
- 2 字节/样本，planar 布局 —— 与代码的 `frame->data[ch] + data_size * i` 访问方式一致

**但代码不依赖这个默认值：** R4 起显式 `request_sample_fmt = AV_SAMPLE_FMT_S16P`，并在 open 后校验。若构建无法满足，`receive()` 拒绝产出音频而不是错误记账。

**复现：**

```bat
run-ffmpeg-probe.bat
```

需要：VS 2019+ 的 `cl.exe`、`external/ffmpeg/include`、`build/ci-windows-msvc/external/ffmpeg/lib`。

---

## 二、`lifecycle_test.cpp` —— C-1 生命周期竞态

**回答的问题：** R5 的存活登记 / 代际戳 / closing 门控，真的能拒绝「等待者在 teardown 完成后醒来」吗？

**为什么用独立逻辑而不是链接真实代码：**

这些是 `ngs.cpp` 内部的静态辅助（`live_voices`、`still_live`、`SystemHostState::closing`），没有公开接口。测试**复制了它们的判断逻辑**并驱动相同的状态机，所以：

- ✅ 能验证**判断逻辑本身**是否正确（这是 bug 所在）
- ❌ 不能验证真实代码调用了这套逻辑（那要靠构建 + 运行验证）

**这个边界必须说清楚，不能把独立测试当成"真实代码已测试"的证据。**

### 覆盖的场景

| 场景 | 期望 | 对应验收标准 |
|---|---|---|
| **等待者获得锁后 teardown 已完成** | 拒绝（返回 invalid handle）| R5 复审核心：线程 A 阻塞、线程 B teardown、A 醒来必须拒绝 |
| 无 teardown 时 | 正常放行 | 不能因为加保护就拒绝一切 |
| **同一地址被重建** | 旧票号被拒绝 | 代际戳的意义：地址复用不等于身份相同 |
| 重建后新票号 | 放行 | 不能因为换过就永久拒绝 |
| `host_state()` 对已释放 system | 返回空，不复活 | acquire-only 语义 |
| `host_state()` 对存活 system | 返回有效 | 不能误伤正常路径 |
| rack 单独释放 | 被发现 | 只查 voice 不够，rack 也要注销 |
| **`uReleaseMsecs == 0`** | 立即静音（amplitude = 0）| C-3：不能只是"没除零"，要有明确行为 |
| `uReleaseMsecs > 0` | 正常衰减，不强制归零 | 不能把有 release 的路径也压成 0 |
| 未 releasing 状态 | 保持当前振幅 | release 逻辑不能影响非 release 状态 |

### 运行

```bat
cl /nologo /EHsc /std:c++20 lifecycle_test.cpp /Fe:lifecycle_test.exe
lifecycle_test.exe
```

无外部依赖，纯 C++20。退出码 0 = 全部通过。

### 当前结果

```
=== 1. waiter must reject after teardown ===
  [PASS] waiter after teardown is rejected
  [PASS] teardown marks data closed
=== 2. no teardown, waiter proceeds ===
  [PASS] waiter without teardown proceeds
=== 3. generation stamp rejects reuse ===
  [PASS] same address, stale ticket rejected
  [PASS] same address, new ticket accepted
  [PASS] rebuild bumps generation
=== 4. host_state is acquire-only ===
  [PASS] released system yields no host state
  [PASS] live system yields host state
  [PASS] acquire does not resurrect
=== 5. rack teardown is observed ===
  [PASS] released rack is detected
  [PASS] live rack is detected
=== 6. zero release length means silence immediately ===
  [PASS] uReleaseMsecs=0 silences at once
  [PASS] uReleaseMsecs>0 keeps ramping (not forced to zero)
  [PASS] not releasing keeps the amplitude
=== summary: 0 failure(s) ===
```

---

## 三、这些测试**不能**替代的验证

| 项目 | 只能靠 |
|---|---|
| 真实代码是否调用了生命周期判断 | 构建 + 运行 |
| 锁序是否真的无死锁 | 运行（游戏中操作）|
| AAC/SBR 语音是否正确 | 运行（听）|
| MP3 三版本的容量边界 | 需要三个版本的样本文件（**未做**）|
| NGS DSP 连续状态 | 需要游戏内触发路径（**未做**）|

**如实标注：MP3 三版本样本测试仍缺失。** R4 复审要求「不能只用 MPEG-1 证明」，我做的是**逻辑边界测试**（三个版本的容量算式），不是**真实样本解码测试**。这两者的差别在 `docs/current-task.md` 的未验证清单里已记录。