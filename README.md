# Vita3K NGS / AAC 音频修复 —— PR 预审阅分支

[![upstream](https://img.shields.io/badge/upstream-7babe8b2-blue)]()
[![build](https://img.shields.io/badge/build-BUILD%3D0%20(3%2F3%20states)-brightgreen)]()
[![runtime](https://img.shields.io/badge/runtime-verified%20by%20user-brightgreen)]()

本仓库是向 [Vita3K](https://github.com/Vita3K/Vita3K) 提交两个独立 PR 的**预审阅分支**。

- **目的：** 在正式 upstream PR 之前，给审阅者一个集中的、可逐轮追踪的审阅载体
- **不是 Vita3K 的 fork**：这里只放补丁、文档和验证证据，不放完整源码树
- **每轮修订同步推送**，`docs/CHANGELOG.md` 记录每轮改了什么、为什么改

---

## 两个 PR

| PR | 主题 | 文件 | 改动 | 解决 |
|---|---|---|---|---|
| **A** | Codec 输出容量与帧长 | 5 | +669 / −42 | 语音半速、卡顿、句尾截断 |
| **C** | NGS 状态生命周期 + DSP | 21 | +2634 / −209 | NGS 启动崩溃、DSP 模块空实现 |

两者**文件零交集、符号零互引**，可独立 apply、独立编译、独立审阅。

---

## 快速开始

```bash
git clone https://github.com/<user>/Vita3K-Audio-Fixes-Review.git
cd Vita3K-Audio-Fixes-Review

# 基线
git clone https://github.com/Vita3K/Vita3K.git vita3k
cd vita3k && git checkout 7babe8b2

# 应用 PR A（6 个提交）
git checkout -b pr-a-aac 7babe8b2
git am ../patches/commits/a-codec/*.patch

# 应用 PR C（25 个提交，另起分支）
git checkout -b pr-c-ngs 7babe8b2
git am ../patches/commits/c-ngs/*.patch
```

或用合并补丁：`git apply ../patches/fix-audio-aac.patch`

### 校验和

| 文件 | 大小 | SHA-256 |
|---|---|---|
| `patches/fix-audio-aac.patch` | 55.4 KB | `D74C2EE242749953CEECA8D4CD8CB7176046243AEC248AC5B25CCA3A0373DE12` |
| `patches/fix-ngs-state-dsp.patch` | 203.0 KB | `18A3923933BAB44C06FC86EAF5E5091D62B065592B607AEAB2B5E4A692C0E2DD` |

补丁用 `eol=lf` 固定换行（见 `.gitattributes`），因此这些哈希在任何检出下都一致。

---

## 为什么拆成两个 PR

**实测确认的职责边界：**

```
PR C 单独   → 正常启动，语音半速       ← C 解决 NGS 启动崩溃
PR A + C    → 正常启动，语音正常       ← A 解决 AAC 半速
PR A 单独   → 无法运行                 ← 上游已崩溃（测试依赖，非代码依赖）
```

| 组合 | 构建 | 运行 |
|---|---|---|
| 纯上游 | — | ❌ 启动崩溃 |
| **PR A 单独** | ✅ | ❌ 上游已崩溃 |
| **PR C 单独** | ✅ | ✅ 正常启动，语音半速（R19 exe `AEFEE434`）|
| **PR A + C** | ✅ | ✅ **语音、BGM、音效全部正常**（R19 exe `9D820F59`）|

目前实机验证到的版本是 **R19**（PR #4576 第二轮复审 13 条修复后）：C 单独 10 分钟正常、A+C 15 分钟高频触发音效无掉音。R17 的对应结果：C 单独 `CF38D3F1`、A+C `1149E7FE`。

**R20 已编译通过（C 单独 `9014606C`，512 目标、199,891 行、零错误），但尚未做实机长测** —— 见 `docs/current-task.md` 的遗留项。

**A 单独无法运行目标游戏，这是测试依赖而非代码依赖** —— 两个 PR 的代码完全独立（见 `docs/current-task.md` 的独立性证明）。

---

## 验证状态

| 项 | 状态 |
|---|---|
| **三种状态全量构建** | ✅ A 单独 / C 单独 / A+C 全部 `BUILD = 0`，全文零错误 |
| **NGS 生命周期门控覆盖** | ✅ **28 个导出**：19 `NgsVoiceAccess` + 5 `PatchAccess` + 2 `Rack::acquire_owner` + 2 `host_state()`，均在访问 guest 数据前取 owner gate |
| **FFmpeg MP3 输出格式** | ✅ **实测 s16p**（`tests/ffmpeg_probe.c`）|
| **MP3 容量边界** | ✅ 三版本算式边界已测（逻辑测试，非样本解码）|
| **ClearContext 专项** | ✅ **逻辑已测**（`tests/decoder_lock_drain_test.cpp`）—— 锁的递归性、`flush()` 失败向上传播；⚠️ 仍无游戏内触发路径，实机不会走到 |
| **MP3 MPEG-1/2/2.5 真实码流** | ✅ **17 项通过**（`tests/mp3_frame_size_test.cpp`）—— 真实解码器确认 1152/576/576；音频内容为静音 |
| **NGS DSP 复用边界** | ✅ **已测**（`tests/module_pass_test.cpp`）—— biquad 历史仅在进入 ACTIVE 时清零；wet=0 仍保干声且延时线继续推进；`Comb::init` 把 damp 夹在 1 以下 |
| DSP 与硬件一致性 | ⚠️ 未验证（近似实现，无真实硬件可比对）|

| 构建 | 轮次 | 日志行数 | ninja target 数 |
|---|---|---:|---:|
| PR A 单独 | R17 | 199,728 | 512 |
| PR C 单独 | R19 | 199,892 | 442 |
| A+C 联合 | R19 | 199,892 | 442 |

**这三行不是同一个版本的统计。** 每行都删除了 `vita3k/` 与 `tools/` 下全部
`.obj`/`.pdb`/`.lib` 后重建，配置相同（`ci-windows-msvc`，Release），但代码本身在不同轮次之间
有变化，因此行数与 target 数不可互相比较。把不同轮次的数字并排当成「配置差异」是文档错误，
此前就犯过。

**未验证项一律如实标注，不把静态审查写成实测通过。**

---

## 需要审阅者判断的问题

1. **C2 的锁序方案** —— 选「加锁」而非「全部 accessor 改返回 `shared_ptr`」。理由：后者要动大量调用点，且每采样路径有开销；锁序与现有 teardown 约定一致。
2. **C3 的 guest 对象残留容器** —— `Rack::voices` / `modules`、`Voice::inputs` 仍在 guest 内存。论证是「分配顺序上的未使用」，**不是格式上的不可写**。
3. **DSP 硬件语义** —— `fDryMB` 疑似 millibel，`nLoopEnd` 未知。代码标 `approximate`，未猜转换公式。
4. **A2 的容量契约形式** —— 成员字段 vs `receive()` 显式参数。

详见 `docs/current-task.md` 第九节。

---

## 目录结构

```
.
├── README.md                      本文件
├── docs/
│   ├── CHANGELOG.md               每轮修订记录
│   ├── current-task.md            本次任务完整说明（技术细节、逐项修复、证据）
│   └── build-logs/                三次全量构建的日志摘要
├── patches/
│   ├── fix-audio-aac.patch        PR A 合并补丁（55.4 KB）
│   ├── fix-ngs-state-dsp.patch    PR C 合并补丁（203.0 KB）
│   └── commits/                   分提交补丁（20 个：A 5 + C 15，供 git am）
├── tests/                         专项测试源码与运行脚本
│   ├── .gitignore                     忽略 runner 编译产物
│   ├── README.md                      测试说明与边界声明
│   ├── ffmpeg_probe.c                 FFmpeg 输出格式实测（5 项）
│   ├── lifecycle_order_test.cpp       锁前窗口顺序（17 项）
│   ├── lifecycle_test.cpp             生命周期竞态（14 项）
│   ├── mp3_frame_size_test.cpp        MP3 三版本真实码流（17 项）
│   ├── patch_lifecycle_test.cpp       Patch 两端与所有权（26 项）
│   ├── envelope_release_test.cpp      Envelope release 行为（12 项）
│   ├── envelope_replay_test.cpp       重播后 release 状态（9 项）
│   ├── envelope_lifecycle_test.cpp    索引钳制与生命周期（14 项）
│   ├── envelope_release_test.cpp      Envelope release 行为（12 项）
│   ├── run-ffmpeg-probe.bat
│   ├── run-lifecycle-order-test.bat
│   ├── run-lifecycle-test.bat
│   ├── run-mp3-frame-size-test.bat
│   ├── run-patch-lifecycle-test.bat
│   └── run-envelope-release-test.bat
└── .gitattributes                 固定 LF，使补丁哈希在任何检出下一致
```

---

## 上游基线

| 项 | 值 |
|---|---|
| 仓库 | `https://github.com/Vita3K/Vita3K` |
| 基线 commit | `7babe8b2` — `sysmem: put a page with no memory below a thread's stack` |
| 补丁基于 | 该 commit 的 `master` |

**注意：** 早期报告使用的基线是 `418c5bb0`。本轮已 fetch 到最新 `7babe8b2`（新 4 个提交，均为 sysmem/kernel 栈相关），与补丁 26 文件**零重叠**，四个补丁全部干净应用。

---

## 许可

补丁部分与 Vita3K 一致（GPL-2.0-or-later）。文档部分 CC-BY-4.0。