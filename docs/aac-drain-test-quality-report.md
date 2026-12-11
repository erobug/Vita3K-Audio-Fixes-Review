# AAC drain 候选补丁：测试质量专项返工报告（R41）

对应返工单：`major.md`（5,850 B，2026-12-12 06:09:28，SHA-256 `0f0c7231…`）。
对应预审提交：`b4d2037`。
本轮结论先说：**生产补丁一行未改；测试从「只比数量」升级为「逐样本比对独立参考」；
25 条断言全部通过，A/B/C/D 四组的 PCM 比较全部 `max_diff == 0`。**

---

## 1. 本轮修改文件

| 文件 | 变更 | 说明 |
|:--|:--|:--|
| `tests/aac_drain_semantics_test.cpp` | 重写 | 确定性波形、正确推进输出指针、独立参考逐样本比对；断言 29 → 25 |
| `tests/README.md` | 修改 | 该套件段落重写；总数 626 → 622，套件数 27 不变 |
| `tests/build-aac-drain-semantics-test.bat` | 新增 | 用项目 FFmpeg 头/库构建，复制 5.x DLL |
| `tests/run-aac-drain-semantics-test.bat` | 新增 | 运行并报告退出码 |
| `docs/aac-drain-round-report.md` | 修改 | 补第 10 节（本轮返工）与断言审计表 |
| `docs/aac-drain-semantics-design.md` | 修改 | 更正「测试已覆盖 PCM 内容」的过度表述 |
| `.gitignore` | 修改 | 补 `tests/swresample-*.dll`、`*.lib` |

**未修改**：`vita3k/codec/src/aac.cpp`、`vita3k/codec/include/codec/state.h`、
`patches/candidate-aac-drain.patch`。

---

## 2. A 组：连续输入的 PCM 内容比较

**输入**：8 个包，每包 2048 帧，48 kHz 立体声 → 24 kHz 单声道。
每包用**不同**的确定性三角波（频率 `220 + 55*(p%8)`，相位随包号推进，左右声道不同），
不再是全流统一的 `0.25f` 常量。

**输出指针**：按 `SceAudiodecUser.cpp:428` 的 `pcm_data += pcm_size_given` 推进，
并复现 `:424` 的 `remaining` 截断。

| 路径 | 样本数 | 说明 |
|:--|--:|:--|
| 旧查询（`swr_get_delay() > 0`） | 1024 | 8 次调用只消费 1 个包 —— bug 复现 |
| 受测路径（修复后） | 8192 | `8 × 2048 ÷ 2` 精确值，8 个包全部消费 |
| 独立参考 | 8192 | 同配置、同输入、无容量限制、尾部已冲 |

**比较结果**：`size_equal=1, common=8192, max_diff=0, differing=0`。

**容差说明**：容差取 **0**，不是放宽。两条路径在同一库、同一输入、同一顺序下运行，
算术结果按位相同；此处给非零容差反而会掩盖错序，而错序正是本比较要抓的。
（下文第 4 节有一个反例，说明为什么「顺序」这个前提必须成立才谈得上容差为 0。）

**独立于参考的自检**：逐包切片检查波形幅度跨度，8 个包全部通过。
这条不经过参考路径，能抓住「模型把同一个包喂了八次」这类错误 —— 那种情况下参考也会重复，
上面的逐样本比对仍然会通过。

---

## 3. B 组：容量不足后的恢复

**流程**（全部在**同一个 decoder 实例**上）：

1. 发送 4 个包并各收一次，建立 4080 样本的积压；
2. 容量设为 **1 byte**（低于一个交错样本帧的 2 字节）；
3. 调用 `receive`，确认无输出；
4. 确认**没有**把 drain 标记为 exhausted；
5. 恢复容量为 `UINT32_MAX`；
6. 继续 `receive`/drain；
7. 收集完整 PCM；
8. 与独立参考逐样本比较。

| 检查 | 观测 | 结果 |
|:--|:--|:--|
| 报告成功而非 API 错误 | `ok=1` | 通过 |
| 不产生样本 | `samples=0` | 通过 |
| 不写调用方缓冲区 | 哨兵 `0x7f7f` 未变 | 通过 |
| 不把 drain 标记为 exhausted | `drain_exhausted=0` 前后一致 | 通过 |
| 不计为进度 | `progress_count` 4→4 | 通过 |
| 恢复后交付积压 | 16 样本 / 1 轮，累计 4096 | 通过 |
| 恢复后能稳定结束 | 1 轮 << 64 | 通过 |
| 完整流与参考逐样本一致 | `max_diff=0` | 通过 |
| 受饿后新包仍能转换 | 1024 样本 | 通过 |

**关于 1-byte 容量的实际行为**：`output_capacity / bytes_per_frame` 得 0，`fits == 0`，
因此 `swr_convert()` **根本不被调用**，函数返回成功且 `samples = 0`。
没有被转换成参数错误，也没有越界写。这一行为**未做任何修改**，测试只是如实记录。

**这一组是返工单认定的最重要测试**，其中第 4 步（不误标 exhausted）正是候选补丁里
`fits == 0` 时不置位这一设计的直接验证。

---

## 4. C 组：EOS 尾部比较

**流程**：4 个包各收一次 → 记录 4080 样本 → 触发真正的 EOS（无帧、无后续包）→
drain 到不再产出 → 收集尾部 → 与独立参考比较。

| 检查 | 观测 | 结果 |
|:--|:--|:--|
| EOS 交付尾部 | 16 样本 / 1 轮 | 通过 |
| 尾部后 drain 不再产出 | 0 样本 / 0 轮 | 通过 |
| 尾部后立即收敛 | 0 轮 | 通过 |
| 非零残余 delay 不与「已结束」矛盾 | `swr_get_delay = 16` 同时 drain 已收敛 | 通过 |
| 含尾部的完整流与参考逐样本一致 | `max_diff=0`，共 4096 | 通过 |

**EOS flush 与普通 drain 的区分**：当前 API **可以**区分 —— 普通 drain 发生在
「还有帧待喂」或「resampler 有积压」时，EOS flush 发生在两者皆无之后。
本组测试显式构造了后者：`frame_feedable == false` 且无新包。
`swr_convert(NULL, 0)` 本身不区分这两种调用，区分来自调用方的状态，这一点已在
`docs/aac-drain-semantics-design.md` 中写明，未把两者混为一谈。

**返工单指出的原缺陷已修正**：旧断言 `total == before_flush + tail` 确实是在同一循环里
用累计值构造的循环论证，现已删除，改为与独立参考比对。

---

## 5. 原有无效或重复断言的处理

从 29 条减到 **24** 条。删除的 5 条都不是因为「跑不过」，而是因为它们无法失败或重复：

| 删除的断言 | 原因 |
|:--|:--|
| A2「样本数与参考一致」 | A3 逐样本比对在 `size_equal` 前提下已蕴含数量 |
| A5「流里有实际音频」 | 由参考比对加输入共同决定，测的是夹具不是逻辑 |
| B8「长度与参考一致」 | 同 A2，被逐样本比对蕴含 |
| B10「未处于永久无产出状态」 | `has_drainable_output() \|\| samples == 0` **恒真**，永不失败 |
| C6「长度与参考一致」 | 同 A2 |
| D1「样本数与输入帧一致」 | 被 D3 逐样本比对蕴含 |

（表列 6 项、实际净减 5 条：B10 是被**替换**而非单纯删除。）

**B10 的替换**是本轮最实质的修正。原断言是：
```cpp
check("...", d.has_drainable_output() || probe_samples == 0);   // 两边都真，恒过
```
现改为真正驱动状态转换：
```cpp
d.send_packet(cursor++);
for (int i = 0; i < 8; i++) { if (!d.receive(...)) break; if (got == 0) break; ... }
check("B9 a decoder that survived starvation still converts new input", progressed > 0);
```

**C2 的收紧**：原 `eos_rounds < 64` 与循环上界相同，只有在真跑满时才失败，实际恒真。
现改为 `< 8`，因为正常收敛只需 1 轮 —— 这样「非零 delay 导致无限 drain」这一失效模式
才会真的被抓住。

---

## 6. libswresample 版本与构建结果

```
compile-time libswresample 5.3.100
runtime      libswresample 5.3.100 / libavutil 59.39.100
[PASS] the runtime libswresample matches the compile-time one
[PASS] the runtime libswresample is major 5, as the project links
```

- 头文件：`F:\Github\Vita3K\external\ffmpeg\include`（submodule `ffmpeg-core@eaf918c`）
- 导入库：`build\ci-windows-msvc\external\ffmpeg\lib\{swresample,avutil}.lib`
- 运行期 DLL：`swresample-5.dll`、`avutil-59.dll`，与 exe 同目录
- 构建：`cl /std:c++17 /EHsc /MD /O2` → `BUILD OK`，仅 1 条 `C4819`（代码页）警告
- 格式：`clang-format --dry-run --Werror` → `exit 0`（格式化后重新构建复验仍 24/24）
- **CI 范围说明**：`.github/workflows/format.yml` 的 matrix 只含 `vita3k` 与 `tools`，
  `tests/` 不在 CI 格式检查范围内。此处仍执行格式化是为了仓库整洁，不代表 CI 要求。

**生产代码未改动核验**：
```
分支 exp-aac-drain @ 98f79f4d
git status --short vita3k/codec   -> 0 个改动
git diff --stat 9a6f4ed1          -> 2 files changed, 52 insertions(+)
```

---

## 7. 测试总数、通过数、失败数

```
25 assertions, 0 failures
OK
```

分组：A 组 4 条、B 组 9 条、C 组 6 条、D 组 3 条、版本自检 2 条。
预审仓库总数：**622 条断言 / 27 个套件**（原 626/27，本套件 29 → 25）。

---

## 8. 是否修改生产补丁逻辑

**没有。** `aac.cpp` 与 `state.h` 本轮零改动，候选补丁仍为 **+52/-0**。

本轮唯一与生产行为相关的新认识是「`swr_convert(NULL, 0)` 会推动滤波器状态」，
但它**不影响**候选补丁的正确性 —— 补丁不改变调用模式，只改变是否允许调用。
该认识影响的是**测试的参考基准怎么建**，已体现在测试里，不需要动生产代码。

按返工单要求，若测试暴露出生产代码问题应「先记录证据、不擅自扩大范围」。
本轮确实**没有**发现生产代码的新问题：B 组第 4 步（`fits == 0` 不误标）与
C 组（非零 delay 下收敛）都是候选补丁设计所预期的行为，且均通过。

---

## 9. 已知限制及尚未解决的问题

1. **实机未验证。** 没有任何硬件测试。PCSG01124 的 NGS 语音是否真的恢复常速、
   PCSG00992 的 NGS 音频是否正常，均未验证。本轮所有结论止于控制流与 resampler 层面。
2. **控制流是转写，不是原函数。** `drain_pending()` 与 pre-send drain 按
   `SceAudiodecUser.cpp` 当前实现转写，驱动原函数需要 guest。resampler 本身是真的。
3. **只覆盖 48k→24k 与 24k→24k。** 判据不含魔数、与采样率无关，但覆盖有限。
4. **只覆盖单声道输出 / 双声道输入。** 其他声道组合未测。
5. **`swr_convert` 的滤波器状态对调用分块敏感**，这是本轮新发现：
   中途 drain 过的流与从未 drain 的流**不是同一信号**（同数量下 `max_diff` 达 7368）。
   因此参考基准必须按受测路径的实际调用模式建立。这意味着「独立参考」的独立性有边界 ——
   它独立于被测**逻辑**，但不独立于被测**调用模式**。已在测试与文档中写明。
6. **无法用真实 AAC 码流。** 测试用确定性波形直接喂 resampler，绕过了 AAC 解码器。
   drain 语义在 resampler 层，这是合理的隔离，但端到端链路未覆盖。
7. **部分容量下的多轮恢复未覆盖。** B 组只测了 1 byte（完全装不下）与恢复后的充足容量，
   中间态（能装下部分待交付样本、需要多轮才能取完）没有测试。这一状态在真实 guest 中更常见。
8. **系统 FFmpeg 无法产出 SBR**（`aac` → `Profile not supported!`；
   `aac_mf` → `Unable to parse "profile"`），SBR 覆盖仍停留在模型层面。

---

## 10. 预审仓库 commit 与 push 结果

- 仓库：`erobug/Vita3K-Audio-Fixes-Review`
- 分支：`main`
- 本轮 commit：`aca02b6`
- 上一轮（被本单审查的）：`b4d2037`
- 生产仓库 `Vita3K/Vita3K` **未推送**
- upstream PR #4577 的 CodeRabbit Major 讨论**未关闭、未更新**

---

## 最终判断：是否值得进入下一轮 upstream 预审

**测试证据这一维度：值得。**

返工单要求的四条现在都有独立证据，且都不是自证：

- 连续输入无丢失/重复/错序 → 8192 样本与独立参考**逐样本相同**，`max_diff=0`；
- 容量不足后安全恢复 → 同一实例从 1 byte 恢复到交付 4096 样本，逐样本一致，且能继续转换新输入；
- EOS 尾部正确交付并退出 → 16 样本尾部 + 0 轮收敛 + 残余 delay 16 并存，逐样本一致；
- 使用项目实际链接的 5.3.100 → 编译期/运行期双断言，major 必须为 5。

**但证据强度有明确边界，不影响「值得预审」，影响的是「预审时该怎么说」：**

- 这些是 **resampler 层集成测试 + 控制流转写的模型测试**，不是端到端、不是实机；
- 「实机是否解决半速语音」仍未验证，这是最大的证据缺口；
- 参考基准的独立性受调用模式约束（第 9 节第 5 条），这一点应当在预审中主动说明，
  而不是等 reviewer 发现。

按返工单结尾的要求：**没有为了让结果好看而降低验收标准**。删除的 5 条断言是
因为它们无法失败或重复计数，不是因为它们跑不过；容差取 0 而非放宽；
`max_diff=7368` 那次失败被追到根因（调用模式不匹配）而不是用容差掩盖。

---

## 11. 预审意见的三处更正（同轮完成）

预审指出三处证据表述不准确，全部成立并已修正。

### 11.1 A3 没有证明八个包彼此不同

**原问题**：A3 只检查每个 1024 样本切片的振幅跨度 > 1000，这只能证明「每段都非恒定」，
不能证明「八段互不相同」。断言名称写的是 "distinct"，名不副实。

**修正**：拆成两条，各证一件事。

- `A3 every packet's slice is a non-constant waveform` —— 只声称非恒定。
- `A4 no two packets deliver the same PCM` —— 28 个切片对逐一比较，要求全部不同。

**反向验证**（这是本条修正的关键证据）：把 `fill_frame()` 的频率和相位改成常量，
即让八个包送出完全相同的波形，然后观察哪些断言失败：

| 断言 | 篡改后 | 说明 |
|:--|:--|:--|
| A2 与参考逐样本一致 | **PASS** | 参考路径也用相同波形，两边一致 → 比对通过 |
| A3 每段非恒定 | **PASS** | 每段仍非恒定 |
| A4 无两段相同 | **FAIL**（15 对相同） | 唯一能发现重复的断言 |

这次实验同时证明了原 A3 的不足：**A2 + A3 的组合对「重复喂同一个包」完全失明**，
必须有 A4。篡改已还原，正常状态下 28 对、0 相同。

### 11.2 版本检查缺少 micro

**原问题**：只比较 major 与 minor，报告却声称「编译期与运行期版本完全一致」。
5.3.101 会通过针对 5.3.100 的一致性检查。

**修正**：加入 `AV_VERSION_MICRO` 比较，断言改名为
`the runtime libswresample matches the compile-time one exactly`。

### 11.3 B 组把已交付样本说成积压

**原问题**：测试记录 4080 样本在容量不足**前**已交付，恢复后只交付 16 个。
把它描述成「backlog（积压）恢复」不准确。

**实测确认**：新增探针，用一份副本 decoder 在受饿时刻测量真正待交付量：

```
actually still owed at starvation: 16 samples (swr_get_delay=16)
delivered before starvation: 4080 samples, drain_exhausted=0
after recovery: 16 samples in 1 rounds, total 4096
```

**修正**：措辞改为 `delivered before starvation` 与
`B6 the samples still owed at starvation are delivered after recovery`，
并在断言旁写明本测试的真实边界：

> 四个包共产出 4096 样本，其中 4080 在受饿前已交付，只有最后 16 个仍待交付。
> 断言证明的是这 16 个样本能挺过 1-byte 调用并在之后交付，**不是**证明大量积压能被恢复。
> 部分容量下的多轮恢复是另一个测试，本轮未覆盖。

这仍然是有价值的测试 —— 它验证的正是候选补丁里 `fits == 0` 时不置位 `drain_exhausted`
这一设计，而 16 个待交付样本恰好是「有东西可交但容量为 0」的最小可观测案例。

**遗留**：部分容量（如能装 8 个样本但欠 16 个）下的多轮恢复未覆盖，已列入已知限制。
