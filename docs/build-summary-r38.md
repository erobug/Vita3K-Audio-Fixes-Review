# R38 构建与验证记录

本文件按预审意见第五部分的要求独立成篇，**不覆盖 R37 的数字**（R37 记录的是 C42 / 42 个
分提交补丁 / 508 条断言，那是当时的状态）。R38 记录的是 C44 / 44 个分提交补丁 / 536 条断言。

延续 R37 的规矩：把「本地工作树已改 / 已进补丁 / 已构建 / 已实机验证 / 已推上游」五种状态
分开记录，不混为一谈。

---

## 一、状态矩阵

| 项 | 状态 | 证据 |
|---|---|---|
| generation 校验已进 C 线补丁 | **是** | `patches/commits/c-ngs/0043-*.patch`（`7a823bea`） |
| generation 必填（去掉 fallback）已进 C 线补丁 | **是** | `patches/commits/c-ngs/0044-*.patch`（`3565ddeb`） |
| 合并补丁已重新生成 | **是** | `patches/fix-ngs-state-dsp.patch`，257,652 B |
| 分提交补丁已重新生成 | **是** | `patches/commits/c-ngs/` 44 个，`patches/commits/a-codec/` 15 个，合计 59 |
| 已从干净基线全量重建 | **是** | 见下「二、构建」 |
| 全套测试通过 | **是** | 536 断言 / 15 正向套件 / 0 失败（另有 1 个反向对照套件，见「三、测试」） |
| clang-format 通过 | **是** | 本轮触及文件 `--dry-run --Werror` 通过 |
| C43/C44 独立实机验证 | **是（C44）** | C 单独包与 A+C 合并包均通过，用户判定；见「四、实机」 |
| 已推上游 PR | **否** | C44 仅本地；未经用户明确声明不推送，见「五、上游」 |

---

## 二、构建

**参数**

| 项 | 值 |
|---|---|
| 分支 | `pr-c-ngs` |
| HEAD | `07543b9c`（构建时）→ 现今 `3565ddeb`（仅注释订正，二进制不变）|
| 基线 | `f58ed333` |
| 提交数 | 44（`git rev-list --count f58ed333..pr-c-ngs`） |
| 构建前工作树 | 干净（`git status --short` 为空） |
| 配置 | `build/ci-windows-msvc/build-Release.ninja` |
| 构建方式 | 全量干净重建（先删 `.obj` / `.pdb` / `.lib`） |
| 日志 | `build-R38-C44b.log`，24,545,235 B |
| 退出码 | **`BUILD_EXIT=0`** |
| 产物 | `build/ci-windows-msvc/bin/Release/Vita3K.exe`，33,350,656 B |
| 版本串 | **`Vita3K v0.2.1 4594-07543b9c-erobug/pr-c-ngs`** |

版本串里的 `4594-07543b9c` 与源码一一对应：提交哈希 `07543b9c` 是构建时的 HEAD，`4594` 是
构建序号。此前记录过的版本串若与提交不对应（例如树已改但未提交就构建），那种记录无法复现，
本轮不采信。

**A+C 合并包（用于实机，不用于推送）**

| 项 | 值 |
|---|---|
| 分支 | `r38ac`（由 `pr-a-aac` 起，`--no-ff` 合并 `pr-c-ngs`）|
| HEAD | `be23005e`（合并提交）|
| 合并基 | `c501be38`（PR A head）|
| 合并入 | `07543b9c`（C44）|
| A 与 C 文件交集 | **空**（合并无冲突，`git grep '<<<<<<<'` 为 0）|
| 构建后校验 | `vita3k/ngs/` 与 `pr-c-ngs` 一致；`vita3k/codec/` 与 `pr-a-aac` 一致 |
| 日志 | `build-R38-AC.log`，24,545,100 B |
| 退出码 | **`BUILD_EXIT=0`** |
| 产物 | 33,363,456 B |
| 版本串 | **`Vita3K v0.2.1 4610-be23005e-erobug/r38ac`** |

合并分支只是测试载体，**不进任何补丁、不推上游**。

**复现命令**

```bash
cd vita3k
git checkout f58ed333
git checkout -b pr-c-ngs f58ed333
git am ../patches/commits/c-ngs/*.patch
git rev-parse --short HEAD          # 应为 3565ddeb（构建包对应 07543b9c，差异仅在注释）
# 全量干净重建 build-Release
```

---

## 三、测试

**536 条断言 / 15 个正向套件 / 0 失败。** 逐套件实跑结果：

| 套件 | 断言 |
|---|---|
| `boundary_math_test.c` | 84 |
| `codec_partly_decode_test.cpp` | 67 |
| `decoder_lock_drain_test.cpp` | 24 |
| `envelope_lifecycle_test.cpp` | 14 |
| `envelope_release_test.cpp` | 41 |
| `envelope_replay_test.cpp` | 9 |
| `envelope_segment_test.c` | 32 |
| `lifecycle_order_test.cpp` | 17 |
| `lifecycle_test.cpp` | 14 |
| `module_pass_test.c` | 20 |
| `mp3_frame_size_test.cpp` | 56 |
| `patch_lifecycle_test.cpp` | 84 |
| `rack_addressing_test.cpp` | 11 |
| `rack_release_wait_test.cpp` | 12 |
| `scheduler_release_test.c` | 51 |
| **合计** | **536** |

`negative_control_test`（反向对照）**不在上述 15 个之内**：它故意还原缺陷模型，验证测试「该失败」。
本轮结果 76 条通过 + **16 条预期失败**，16 条全部落在两个被还原的模型里（调度器 4 条、包络 12 条）。
**它失败是对的**，不该计入通过数，也不该被当成回归。

`mp3_frame_size_test` 需要 `FFDIR` 指向含 FFmpeg 头的 checkout，未设置时以 `ONE_RC=1` 退出并打印
`ERROR: no FFmpeg headers`。这不是测试失败，是环境未配。

### 证据类型的限制（重要）

上面 536 条全部是**独立重实现的模型测试**，不链接 Vita3K 生产代码。因此它们支持的结论只有：

> 「模型测试覆盖了该反例」

**不能**表述为「生产释放路径已通过集成测试」。模型与生产代码可能漂移，漂移时模型仍会 PASS。
本轮新增的 C44 fail-closed 规则在模型里有对应实现与断言，但生产代码的正确性依据是代码审查
（见 `docs/current-task.md`）与编译链接，不是这 536 条断言。

---

## 四、实机

**两个包都跑过，用户判定通过。** 但要说清每个包各自能支持什么结论：

| 包 | 内容 | 实机结果 | 这个结果能支持什么 |
|---|---|---|---|
| `Vita3K_R38_C_07543B9C` | C44 单独 | **通过** | `PCSG00992` 音频正常，**不需要 PR A**；`PCSG01124` 仍半速（预期）|
| `Vita3K_R38_AC_BE23005E` | A + C44 | **通过** | 合并线未退化，两个游戏均正常 |
| `Vita3K_R37_C_FIXES` | C42 | 通过 | **历史结果，不代表 C43/C44** |
| `Vita3K_R37_AC_0A95306A` | A+C42 | 通过 | 历史结果，同上 |
| — | C43（`7a823bea`） | 无独立运行 | 其改动被 C44 包含，C44 的实测覆盖了这条路径 |

**这轮实测修正了一条此前不准确的记录：`PCSG00992` 只需要 C，不需要 A。** 此前把「C 单独时
语音半速」写成对所有目标游戏成立；实际这条观察只属于 `PCSG01124`（语音走 AAC）。`PCSG00992`
的语音在 NGS 内部解 ATRAC9，不经过 AAC，所以 C 到位即正常。两个 PR 因此各有独占受益游戏。

**这个实机能证明的边界。** C43/C44 只改「voice 释放时如何判定 patch owner 记录归属」，
正常播放不经过那个比较 —— 只有释放才走。所以实机跑通说明的是**正常路径未被破坏**，
不是「新规则在极端条件下正确」。后者的证据是模型测试（覆盖了反例）加代码阅读，
两者不能互相替代。

---

## 五、上游

| 分支 | head | 上游状态 |
|---|---|---|
| `pr-a-aac` | `c501be38` | 已推，#4577 |
| `pr-c-ngs` | `7a823bea`（C43） | 已推，#4576 |
| `pr-c-ngs` | `3565ddeb`（C44，实机包为 `07543b9c`） | **已推送，PR #4576** |

C44 未经用户明确声明不推送。上游 review thread 也不关闭（预审 §六.3）。

---

## 六、采样率观测的两次记录（不可混用）

两次观测属于不同轮次、不同场景，合并引用会得出错误结论：

**R37（单一场景，已过去）**

| 项 | 值 |
|---|---|
| 游戏 | 《金色琴弦》相关场景（R37 轮次） |
| 观测 | 端口采样率出现 **24000 / 48000** 两种 |
| 当时结论 | 曾据此外推出「可能是半速」的假设 |
| 现状 | **该假设未被证实**，R33 也已证明 24000 侧是**降采样**而非升采样 |

**R38（三款游戏，本轮）**

| 游戏 | `sceAudioOutOpenPort` 观测 | 采样率 |
|---|---|---|
| 《遥かなる時空の中で3 Ultimate》 | 8 个端口 | **全部 48000** |
| 《金色琴弦》 | 若干端口 | **全部 48000** |
| PCSG01183 | 若干端口 | **全部 48000** |
| PCSG00786 | — | 走另一条路径，见下 |

合计 8+ 个端口，`type=0`（MAIN）**全部 `freq=48000`**；未观测到 `type=1`（BGM）或 `type=2`（VOICE）端口。
14 次 AAC 解码全部 `declared=48000 Hz`。

**这两组数字不能相加也不能互相印证。** R37 的 24000 属于单场景观测，R38 的三款游戏没有复现它。
把它们并列成「有时 24000 有时 48000」是错误归纳。

---

## 七、临时探针的地位

本轮为诊断加了 5 个探针（`PROBE audio port` / `PROBE audio out` / `PROBE audiodec create` /
`PROBE ngs init` / `PROBE aac output`），分布在 `SceAudio.cpp`、`SceAudiodecUser.cpp`、
`SceNgs.cpp`、`aac.cpp`。

**这些探针只存在于 `diag-aac-port` 分支与诊断包里，不属于正式补丁系列。** 已验证
`patches/fix-ngs-state-dsp.patch` 中五个探针字符串出现次数均为 **0**。诊断结束后它们不进入 PR。

---

## 八、本轮之外的遗留

1. **AAC Major（#4577 `PRRT_kwDOBxl-xM7C09UM`）保持 unresolved。** 探针证据已一边倒（全 48000），
   但预审 §三 明确要求「暂时不要关闭」，§六.4 要求「除非有足够证据证明原问题不成立」。
   CodeRabbit 自己已撤回半速结论（「I overstated the half-speed finding…」「I will not mark the
   finding as addressed.」），我方回复也说明 resolve 会断言超出证据范围。故维持未解决。
2. **#4576 的 `PRRT_kwDOBxl-xM7C9IWT`**（`ngs.cpp:380`）对应 C43，已提交，回复与 resolve 待做。
3. **`PRRT_kwDOBxl-xM7CFLQX`**（rack size 回绕）在 C42 已修，回复已发，仍未 resolve。
