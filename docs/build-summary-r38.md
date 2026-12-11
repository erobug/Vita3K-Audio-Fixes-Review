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
| generation 必填（去掉 fallback）已进 C 线补丁 | **是** | `patches/commits/c-ngs/0044-*.patch`（`07543b9c`） |
| 合并补丁已重新生成 | **是** | `patches/fix-ngs-state-dsp.patch`，253,429 B |
| 分提交补丁已重新生成 | **是** | `patches/commits/c-ngs/` 44 个，`patches/commits/a-codec/` 15 个，合计 59 |
| 已从干净基线全量重建 | **是** | 见下「二、构建」 |
| 全套测试通过 | **是** | 536 断言 / 15 正向套件 / 0 失败（另有 1 个反向对照套件，见「三、测试」） |
| clang-format 通过 | **是** | 本轮触及文件 `--dry-run --Werror` 通过 |
| C43/C44 独立实机验证 | **否** | **本轮没有做**，见「四、实机」 |
| 已推上游 PR | **否** | C44 仅本地；未经用户明确声明不推送，见「五、上游」 |

---

## 二、构建

**参数**

| 项 | 值 |
|---|---|
| 分支 | `pr-c-ngs` |
| HEAD | `07543b9c` |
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

**复现命令**

```bash
cd vita3k
git checkout f58ed333
git checkout -b pr-c-ngs f58ed333
git am ../patches/commits/c-ngs/*.patch
git rev-parse --short HEAD          # 应为 07543b9c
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

**C43 / C44 没有独立实机验证。** 必须说清楚，不能借用旧结论：

| 包 | 内容 | 实机结果 | 说明 |
|---|---|---|---|
| `Vita3K_R37_C_FIXES` | C42 | **通过** | 历史结果，**不能**代表 C43/C44 |
| `Vita3K_R37_AC_0A95306A` | A+C42 | **通过** | 历史结果，同上 |
| — | C43（`7a823bea`） | **未测** | 只做过编译链接与模型测试 |
| — | C44（`07543b9c`） | **未测** | 本轮刚构建完 |

理由：C43 改的是释放路径的比较方式，C44 在此基础上把 fallback 去掉。两者都只影响
「voice 释放时如何判定 patch owner 记录归属」，正常播放路径不经过该分支；但没有实机数据就不能
声称它在真实游戏里无回归。**这一项等用户实机。**

---

## 五、上游

| 分支 | head | 上游状态 |
|---|---|---|
| `pr-a-aac` | `c501be38` | 已推，#4577 |
| `pr-c-ngs` | `7a823bea`（C43） | 已推，#4576 |
| `pr-c-ngs` | `07543b9c`（C44） | **仅本地，未推** |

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
