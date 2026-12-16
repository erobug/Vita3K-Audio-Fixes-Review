# 修订记录

本文件记录每一轮审阅后的修订内容、触发原因和验证结果。

**格式：** 每轮一节，倒序排列（最新在上）。每节包含：触发原因 → 逐项修复 → 验证结果 → 遗留问题。

---

## 整理 BGM 循环修复资料（2026-12-16）—— 结论、更正与参数化脚本入库

### 触发原因

BGM 循环修复的结论此前只保存在本机资料目录与旧实验记录中，其中还混有已撤回的
「修复导致卡顿」结论与作废的「`loop_end` 需 1024 帧对齐」说法；修复脚本也仍是写死本机
路径的一次性脚本。需要把有效信息整理进预审仓库，并明确与 PR A / PR C 无关。

### 逐项修复

| # | 项 | 修法 |
|--:|:--|:--|
| 1 | 文档入库 | `docs/bgm-loop-fix/` 收录 7 份有效文档（根因最终、更正、实验清单、三份游戏说明、五作明细），新增索引 `README.md` |
| 2 | 作废结论 | 各文档统一为 margin 规则（`margin < 1024` 不循环、对齐无关）；标明「帧边界对齐」已作废，卡顿为探针页错误（`CORRECTION_STUTTER_WAS_PROBE.md`） |
| 3 | 归责口径 | 统一为「资源侧修复有效且已验证；模拟器侧审计未发现缺陷；定论待硬件证据」，不再写「模拟器缺陷已排除」 |
| 4 | 脚本参数化 | `tools/bgm-loop-fix/` 收录 8 个脚本 + README：路径改用 `--ux0`/`--bgm`/`--src` 与 `%VITA3K_UX0%`，判定改为 margin，修复 `bgm_margin_audit.py` 的 448 假设与 `p1157_fix.py` 的恒真检查，补 `verify_five_patches.py` 的 `.backup` 回退 |
| 5 | 索引与状态 | README 增加 BGM 章节与目录树中的 `docs/bgm-loop-fix/`、`tools/`；`current-task.md` 的排除项与 BGM 段落改为指向本目录 |
| 6 | 未收录 | 二进制 `Bgm.dat` 及修复副本、探针与撤回的 M39–M41 数据、写死路径的 `gen_5games_docs.py` 与破坏性的 `deploy_patches.py` 不入库 |

### 验证结果

| 项 | 结果 |
|---|---|
| `verify_five_patches.py`（五作） | 全部通过；差异字节 69/97/95/96/345，全部落在 `loop_end`，修复曲目 40/51/50/52/176 恰为 margin=1024，文件大小与其它字段不变 |
| `verify_model_five.py` | delay 无负值，spb=1024 模型对全部曲目成立 |
| `p1157_scan2.py` / `p1157_fix.py` | `.BACKUP`：40 首中 7 首无 smpl，33 首 margin 7~952、`+255`；修复输出 SHA-256 与游戏目录一致 |
| `bgm_margin_audit.py` / `bgm_align_loops.py` | `.backup`：44 首 margin<1024；修复输出 70 差异字节、SHA-256 与游戏目录一致 |
| `loopfix_five_games.py` | 对当前游戏目录 dry-run 需修正 0；对备份临时副本 `--apply` 后五作与游戏目录 SHA-256 一致 |

### 遗留问题

- 五作 369 首与 PCSG01157 33 首**没有逐曲听测**，只做了字节级验证；PCSG00921 已实机确认。
- 134 首 0.1 秒小音效循环由 99.7 ms 缩短到 80.0 ms，回退方式为恢复 `Bgm.dat.orig` 后 `--skip-tiny`。
- 真实硬件行为与 `+255` 偏移的含义仍待证据。

---

## v6-baseline 对齐上游 + A+C + loopfix（2026-12-16）

### 做了什么

1. **v6-baseline 对齐上游**：从 `origin/master`（`1cc3d4b1a`，与 `upstream/master` 相同）重建，
   丢弃旧的 `fd8a0bb21` 基线；应用评审后的 A+C 两份补丁：

   | 补丁 | 内容 | 文件数 | sha256 |
   |:--|:--|--:|:--|
   | `fix-a-aac.patch` | `vita3k/codec` + `SceAudiodec` | 6 | `a60d7d8b…` |
   | `fix-ngs-state-dsp.patch` | `vita3k/ngs` + `SceNgsUser` | 23 | `55966266…` |

   两补丁均干净应用、零冲突。提交 `f4040d1a3`（父提交 `1cc3d4b1a`）。
   29 files changed, 4952 insertions(+), 281 deletions(-)。

2. **loopfix（#4648）**：在 A+C 之上加一行修复 `info.bit_rate = BIT_RATE / 1000`
   （AT9 的 BIT_RATE 是 bps，`SceAudiodecInfo` 期望 kbps；不换算会让 guest 的 BGM 环形缓冲
   在循环点欠载、播一遍后静音）。该修复在 PCSG00921 上用**原始未修改的 `Bgm.dat`** 实测通过
   （BGM 正常循环）。

   提交 `efdcfb317`（父提交 `f4040d1a3`）：
   ```
   SceAudiodec: report ATRAC9 bitrate in kbps

   Adapted from enthhende's fix:
   https://github.com/enthhende/Vita3K-RubyParty/commit/1de95c889adf8b274576887d78a8bd515f331a62
   ```
   补丁存档：`patches/fix-loopfix-4648.patch`。

### 分支 / 提交

| 项 | 值 |
|:--|:--|
| 分支 | `v6-baseline`（已推送到 `origin/v6-baseline`）|
| `1cc3d4b1a` | 上游 master = origin/master |
| `f4040d1a3` | 上游 + A + C |
| `efdcfb317` | 再 + loopfix（最终）|

### 构建与实机

| 包 | 分支/提交 | exe SHA-256 | 实机 |
|:--|:--|:--|:--|
| 任务 1 | `f4040d1a3` | `b40ed64465de929d…` | ✅ 通过 |
| 任务 2（分享包）| `efdcfb317` | `a28c932ea966c433…` | ✅ 通过（PCSG00921 原始 `Bgm.dat` 循环正常）|

### 约定

**之后所有构建都在 `v6-baseline` 之上单独打上这个 loopfix 补丁**（`patches/fix-loopfix-4648.patch`）。

### Bgm.dat 状态

- 任务 2 测试前已将 `AppData/.../PCSG00921/bgm/Bgm.dat` 还原为**原始版**（`6dcc50b0…`），
  留档 `Bgm.dat.loopfixed`（`c68bda04…`）。
- 需要时用 `cp Bgm.dat.loopfixed Bgm.dat` 恢复 loopfixed 版。

---

## 时钟判定收尾（2026-12-12）—— 六轮实机测量、证据口径修正与遗留限制

### 触发原因

`a3cf862` 之后，时钟判定文档已有六轮实机数据，但存在三处口径问题：

1. **第六轮实时性测量的首尾计数不一致** —— 拿「第一条 `NGS consumed` 到最后一条」的时间跨度，
   去比 N 个完整 buffer 的 PCM 时长，起点少算一个 buffer；
2. **实验次数表述错误** —— 第六轮是**一次运行内三段独立对白片段**，却被写成「三次独立」；
3. **NGS/AAC 关联证据表述过强** —— 地址不共享、哈希零命中，却仍有「同一条链」的措辞。

同时缺少一条显式约束：任何要重新启用采样率转换的方案，必须先解释如何避免已观察到的回归。

### 逐项修复

| # | 项 | 修法 |
|--:|:--|:--|
| 1 | 统计口径 | 改为「`NGS src` 起点 → 最后一个 buffer 消费完成」，写明公式、字节数、PCM 格式、时间边界；结论表述为**约 1.000×**，不再强调三位小数 |
| 2 | 实验次数 | 全文统一为「**三段独立对白片段，一次运行**」 |
| 3 | 关联证据 | 在 `clock-determination.md` 新增 6.2.1「关联证据的完整口径」七条，逐条限定能与不能 |
| 4 | 历史回归约束 | 新增「一之二、Historical Regression Constraint」，列出四条已观察到的回归与禁止事项 |
| 5 | 索引与状态 | `clock-determination.md` 四轮 → 六轮；README 关联实验状态改「已完成」并补十三份日志清单；第十一节改为「未来可选方案」；新增本节 |

### 计算结果（新口径）

```
起点 = 该段第一条 NGS src 记录
终点 = 该段最后一个 buffer 的消费完成记录
PCM 时长 = 消费字节数 ÷ (32000 Hz × 2 ch × 2 B) = 字节数 ÷ 128000
比值 = PCM 时长 ÷ (终点 − 起点)
```

| 段 | 起点 | 终点 | 墙钟 | buffer | 字节 | PCM 时长 | 比值 |
|--:|:--|:--|--:|--:|--:|--:|--:|
| 1 | 09:24:59.874 | 09:25:16.506 | 16.632 s | 1040 | 2,129,920 | 16.640 s | **1.00048** |
| 2 | 09:25:35.183 | 09:25:52.586 | 17.403 s | 1088 | 2,228,224 | 17.408 s | **1.00029** |
| 3 | 09:25:58.816 | 09:26:17.423 | 18.607 s | 1164 | 2,383,872 | 18.624 s | **1.00091** |

三段均约 1.000×，最大偏差 0.09%。

### 验证结果

- 用户报时与日志三段一一对应，偏差 −1.49 ~ +0.18 s，有正有负（人工计时误差形态）；
- 由此确认 16 kHz 单声道 + SBR → 32 kHz 这条路径承载**对白语音**；
- 听感完全正常。

### 遗留问题

1. **32 kHz 路径：来源成立，字节同一性不成立。** 来源由「会话中无其他 32 kHz 来源
   + 3 次 SBR 创建对应 3 段 voice + 多秒级窗口对应 + 同机制在 48 kHz 路径已字节级证实」
   支撑；但两侧 buffer 地址不同、哈希零命中（0 / 2490，48 kHz 那路是 100%），
   中间的处理未被追踪。按用户决定**不再追后者**，作为开放问题记录。
2. **毫秒级时间相邻不构成证据** —— NGS 调度刻度 512/48000 ≈ 10.67 ms，相关探针只在节拍边界触发。
   本仓库三处曾以此作论据，已就地更正。
3. **语料全部是「解码器速率 ≥ 声明速率」**，没有反向样本；直通在反向情况下的行为未被覆盖。
4. **未声明 guest 通过 `DecoderQuery::SAMPLE_RATE` 获得实际速率** —— 该调用从未被记录。

### 上游回复

本轮按用户指示向 CodeRabbit 的未解决 Major 线程发了回复（**仅评论，未关闭线程、未修改代码**）：

- 线程 `PRRT_kwDOBxl-xM7C09UM`（`vita3k/codec/src/aac.cpp`）
- 评论：https://github.com/Vita3K/Vita3K/pull/4577#discussion_r4896069175
- 内容：六轮实机证据、三段对白约 1.000× 实时、方向性实验（旧判断卡死 / 新判断 1.92×）、
  明确列出「不声称」的四条，以及 drain candidate 不进入本 PR 的决定
- 补充说明（同日）：https://github.com/Vita3K/Vita3K/pull/4577#discussion_r4896080882 ——
  更正自己在正文里把「数据来源」与「字节同一性」捆在一起的说法：**来源成立**，字节同一性不成立

### 本轮未做的事

不修改生产代码；不改变 AAC pass-through 行为；不把 drain candidate 加入 PR #4577；
不追查 32 kHz 数据来源；不向 `Vita3K/Vita3K` 推送。

---

## R38 —— 补上释放路径的 generation 不对称，并实测三条音频路径

R37 推送 C42 之后，#4576 上只剩 2 条未解决 inline thread。这一轮处理其中的 line-380。

### 触发原因

`PRRT_kwDOBxl-xM7C9IWT`（`vita3k/ngs/src/ngs.cpp:380`，Minor，Functional Correctness）指出：
读侧 `SceNgs.cpp:188/197` 用 `still_live(voice, generation)` 校验两端，**但退役侧只用宿主地址比较**。
`PatchOwner` 早就存了 `source_generation` / `dest_generation`，却从来没被读过。

实际后果比「写了个没用的字段」严重：目的端被释放后，owner 记录**刻意保留**（`ngs.cpp:365-369`
写明是为了让已排队的音量仍可写入）。这个残留记录会匹配 guest 在该地址**后来新建**的 voice；
释放这个替换者时，`ngs.cpp:380` 的地址比较成立，于是清掉仍然存活的源端路由槽；
而 `Voice::patch()`（`:698`）**先激活槽位、后发布 owner 记录**（`:714-727`），
所以在这个窗口里发生的释放会拆掉一个创建时刚刚报告成功的路由。

### 修法

在 `Voice::release_host_state()` 的 `patch_owners` 循环之前，从 `live_voices` 取 `self` 的
generation（同一个 `host_tables_mutex` 下，安全——三个拆除点 `:1095/:1224/:1378` 都是
先 `release_host_state` 后 `unregister_live`，所以记录还在）：

```cpp
uint32_t self_generation = 0;
bool self_generation_known = false;
if (const auto live_it = live_voices.find(k); live_it != live_voices.end()) {
    self_generation = live_it->second.generation;
    self_generation_known = true;
}
const auto is_this_voice = [&](const Voice *voice, uint32_t generation) {
    return voice == self && (!self_generation_known || generation == self_generation);
};
```

三处比较改为 `is_source` / `is_dest`，其中槽位退役要求
`is_dest && owner.source && owner.source != self && ...`。查不到 generation 时退回原来的
纯地址比较，所以行为不会比修复前更严格。音量暂存那条路径不读目的端，不受影响。

### 验证

| 项 | 结果 |
|---|---|
| `clang-format --dry-run --Werror vita3k/ngs/src/ngs.cpp` | ✅ 干净 |
| 增量编译 `ngs.cpp.obj` | ✅ `INCEXIT=0` |
| `patch_lifecycle_test` 第 13 节（新增 7 条断言） | ✅ `0 failure(s)` |
| 全量干净重建 | ✅ `BUILD_EXIT=0` |

第 13 节专门构造了这个场景：释放目的端 → 在同一地址新建替换者 → 用替换者的 generation
做扫描。断言包含「纯地址扫描会错误地清掉刚激活的槽位」和「generation 感知的扫描不会」。

### 追加：C44 把 fallback 去掉（`3565ddeb`，已推 #4576）

C43 还有一个不干净的地方：generation 读不到时退回按地址比较。而「按地址比较」正是 C43 要消灭的
匹配错误，保留它等于给不变量留一个后门。用户指出这一点后，改成 fail-closed：读不到 generation
就判定不匹配，什么都不退役。

三条支撑条件（写进代码注释，并在模型测试各有一条断言）：

| 条件 | 事实 |
|---|---|
| 1 | `register_live()` 无条件设 `entry.generation = next_voice_generation++`，计数器从 1 起 |
| 2 | `Voice::init()` 在**一切可能失败的初始化之前**无条件 `register_live()`（前面只有 `rack = mama;`），无失败返回；`constructed_voices++` 在 `init()` **之后** |
| 3 | `unregister_live()` 是唯一擦除 `live_voices` 的地方，三个拆除点都是先释放后注销 |

条件 2 的窄窗口（登记后抛异常 → `constructed_voices` 未加 → 悬挂登记）R39 重新查过，因为
`std::set_terminate` 只能证明异常**抵达** terminate 时的行为，不能证明它**不会先被捕获**。
逐层查了 `init()` → `init_rack()` → `sceNgsRackInit` → `EXPORT`/`make_bridge` → `call_import` →
`kernel/src/thread.cpp` 的 import 分派，**全程无 `catch`**（`thread.cpp` 全文无 `catch`）。
异常因此必然穿出线程体 → `std::terminate` → `terminate_handler`（`util/src/logging.cpp:61-78`）
记录后 `std::abort()`。所以「继续运行且 `constructed_voices` 未增」的状态不成立。

这是静态追踪当前调用图的结果，不是动态观测；也没有做异常注入实验。

**读侧的作用被 R39 订正过。** 此前写「悬挂登记即使存在也会被读侧拒绝」，这个无条件说法是错的。
`still_live()` 只查地址在不在 `live_voices`、generation 相不相等，而 `VoiceLiveness` 没有
「初始化完成」标志。所以地址复用（generation 不符）读侧能拒绝；**原地址 + 原 generation 但
`init()` 未完成时，读侧返回 true**。generation 防的是地址复用误认，不是初始化是否成功。

当前调用图下后者不会出现（无 catch → `abort`）。真实结构是：读侧覆盖地址复用，「未完成初始化」
靠调用图排除，不能指望读侧兜底。

**没有加 RAII 登记回滚**：当前路径 `abort` 前不会执行析构，加了不会跑。但此前「RAII 对未来
catch-and-continue 无效」的说法**也是错的**——catch 在 guard 作用域**之外**时，异常离开 `init()`
会触发栈展开执行 guard，注销发生在 catch 之前，RAII 确实有效；只有 catch 位于 guard 作用域**之内**
且未离开该作用域时才失效。真引入捕获并继续时，`init()` 拆成登记+提交两段式比 RAII 更彻底。

顺带删掉 `owner.source == nullptr` 分支：`register_patch_owner()` 只在两端 `acquire_owner` 都成功时
调用，而 `acquire_owner` 对 null 返回 false，记录一定有 source。新语义下前一个 `continue` 已跳过它，
留着是误导性死代码。

验证：`CHK_EXIT=0`、`clang-format` 干净、`patch_lifecycle_test` 84 条断言全过、全量干净重建
`BUILD_EXIT=0`（C 单独 `4594-07543b9c-erobug/pr-c-ngs`；A+C 合并 `4610-be23005e-erobug/r38ac`）。

**实机：两个包都跑了，均通过。** C 单独包（`Vita3K_R38_C_07543B9C`）验证了 `PCSG00992` 音频
正常，A+C 包（`Vita3K_R38_AC_BE23005E`）验证合并线未退化。`PCSG01124` 在 C 单独下**仍半速**，
符合预期 —— 它需要 PR A。

这轮实测还带来一个此前记录不准确的事实修正：**`PCSG00992` 只需要 C，不需要 A**。此前把
「C 单独时语音半速」写成对所有目标游戏成立，实际只属于 `PCSG01124`。`PCSG00992` 的语音在
NGS 内部解 ATRAC9，不经过 AAC。

### 顺带：三条音频路径的实测

给 5 个位置加了临时探针（只在诊断分支，不进任何补丁），跑了三个标题：

| | PCSG00786 | PCSG01183 | PCSH00054 |
|---|---|---|---|
| `libngs` | 否 | 是 | 是 |
| `sceAudiodec` 建解码器 | 13（12 ATRAC9 + 1 AAC） | **0** | 18（5 ATRAC9 + 13 AAC） |

这解释了「为什么有的游戏全程不触发 AAC 探针」：PCSG00786 的语音主体是 **ATRAC9**，
而 PCSG01183 干脆把解码放在 **NGS 内部**（`atrac9.cpp:83` 直接 `make_unique<Atrac9DecoderState>`），
绕过整个 `sceAudiodec` 导出层。三个标题里唯一都触发的是 `sceAudioOutOutput`。

详细数据见 README「R38 音频路径实测」一节。

### 遗留问题

- C43 `7a823bea` **尚未推送上游**，等用户声明。
- `#4577` 的 AAC Major 仍 open。探针已经测掉它的前提（三个标题全是 MAIN / 48000，从未出现
  VOICE 端口），但按 README §七 的纪律，**不为了关线程而关**，等这条回复写好再定。
- 诊断分支 `diag-aac-port`（`b85f193d`）**不推送任何地方**。

---

## R37 —— 修掉 CodeRabbit 反证的两处缺陷

R36 我把 9 条 inline thread 全部标成 resolved 并逐条回复。CodeRabbit 对其中 3 条不认可，
并且给出了具体反证。这一轮承认并修掉其中两处**真缺陷**。

### 触发原因

两条反证都成立，而且都推翻了我给的理由：

1. **`l-xM7CFLQX`（`ngs.cpp` `get_required_memspace_size()`）**——我引用 `align3_wide` 说
   已用 64 位取整。但**取整不是问题所在**：`patches_per_output`（int32，只校验 `>= 0`）
   与 `output_count`（uint32，只校验 `!= 0`）在 **int64** 里连乘，再乘 `sizeof(Patch) = 36`，
   溢出发生在**乘的时候**，取整阶段早就晚了。真实的量可以是 `18446744076911109144`，
   int64 负溢出后折成 `3201557528`（约 3 GB），通过末尾闸门被接受。
2. **`l-xM7CFLQR`（`ngs.cpp` `Voice::release_host_state()`）**——我说 `PatchAccess` 会重校验两端
   所以保留记录安全。CodeRabbit 指出：`PatchAccess` **不负责放行**（放行由 inactive-slot 检查做），
   而 `ngs.cpp:397` 在 B 释放时删掉记录，于是三个 volume setter 全部返回
   `SCE_NGS_ERROR_INVALID_HANDLE`。

### 修法

**一、乘前定界**（见 `docs/current-task.md` R37）。函数返回 `uint32_t`，末尾本就有
`total > UINT32_MAX - 8 → return 0` 的闸门，于是把同一上限提前用在因子：

```cpp
const uint64_t max_patch_term = static_cast<uint64_t>(UINT32_MAX) - 8;
uint64_t patch_bytes_exact = static_cast<uint64_t>(description->patches_per_output)
    * static_cast<uint64_t>(output_count);
if (patch_bytes_exact > max_patch_term / sizeof(ngs::Patch))
    return 0;
patch_bytes_exact *= sizeof(ngs::Patch);
```

第一乘无需守卫（`INT32_MAX × UINT32_MAX < 2^63`），第二乘用除法比较、自身不会溢出。
**注意饱和到 `UINT64_MAX` 是错的**——随后 `align3_wide(UINT64_MAX, 4)` 会加 3 回绕成 0，
比原来的 bug 更糟。

**二、按"谁拥有这块分配"决定删不删记录**。patch 是从**源** rack 的池分配的
（`Voice::patch()` 跑在源上），所以：

- 源离开 → 销毁分配 → 删记录（`registry miss` 仍然是"patch 真没了"的可靠信号）；
- 只释放 dest → 分配还在 → **保留记录**，volume setter 继续能写 `volume_matrix`。

并把 `acquire_patch_owner()` 的 `dest != nullptr` 要求去掉，它本来就挡住了
`Require::SourceOnly` 的调用者。

保留陈旧 dest 指针为何安全：`still_live()` 只把指针当 map key、**从不解引用**；generation 来自
单调计数器，同一 guest 地址上重建的 Voice 拿不到旧号，所以 `Require::BothEnds` 仍会拒绝。

### 我先前写错过一次

第一次编辑时我插入了一段注释，声称"dest 释放后共享的 scheduler 锁就没人仲裁了"。**这是错的**：
`PatchAccess` 锁的是 `host->scheduler.mutex`，那是 **system 级** 的互斥量，由记录里的
`shared_ptr<SystemHostState>` 保活，既不归 dest 所有，也不会因为 dest 退出而失效。这段论证已删除。

### 验证

- 全量重建 `pr-c-ngs`，`BUILD_EXIT=0`，无 `error C`/`error LNK`
- 18 套件 / **494** 条断言全过；`patch_lifecycle_test` 新增 16 条覆盖两处修复
- `clang-format --dry-run --Werror` 两个文件均通过

### 遗留

- **没有推 PR。** 本轮授权是"都修"，不含推送。
- AAC 半速那条（`l-xM7C09UM`）维持原判断，thread **故意留着不 resolve**。

---

## R37 补正 —— 生产修复没进补丁，以及测试自身的 UB

R37 第一次提交（`f919996`）里，我只改了 README / CHANGELOG / current-task / 测试文件。
生产代码的修复留在了主仓工作树里，**没有导出到 `patches/`**。复核当面指出，这是实际失误，不是表述问题。

复现（修订前）：

```
$ grep -n "static_cast<int64_t>(description->patches_per_output)" patches/fix-ngs-state-dsp.patch
3921:+        static_cast<int64_t>(description->patches_per_output) * static_cast<int64_t>(output_count)
$ grep -n "owner != nullptr && source != nullptr" patches/fix-ngs-state-dsp.patch
3349:+    return owner != nullptr && source != nullptr && dest != nullptr;
```

也就是说 `patches/commits/c-ngs/` 只有 0001–0041，合并补丁仍是旧实现，而文档已经宣称"修完了"。
这正是「文档说修了、交付物没修」的偏差，比代码写错更难被发现，因为所有测试都在新代码上跑。

**补正内容：**

1. 主仓 `pr-c-ngs` 提交 C42 = `1ded0f91`（此前只存在于工作树）
2. 导出 `patches/commits/c-ngs/0042-*.patch`，C 线 41 → **42** 个提交
3. 重新生成 `patches/fix-ngs-state-dsp.patch`：23 文件 / 4894 行，旧代码已消失
4. 干净基线 `f58ed333` 独立工作树里逐条累积应用 **42/42 成功**
5. 应用结果与 `pr-c-ngs` 覆盖的 23 个文件 **`cmp` 逐字节一致**
6. `README.md` badge 与当前状态段同步（R36 → R37，C41 → 42，runtime R35 → R37）

**测试第 12 节自身的未定义行为**（复核第二部分）：

原写法 `(int64_t)a * (int64_t)b * sizeof_patch` 本身就是有符号溢出，属 C++ UB —— 用 UB 去证明
另一个 UB 是错的。改为 `uint64_t` 模 2^64 运算显式复现旧行为，并断言结果确为 `3201557528`；
同时抽出 `patch_term_refuses()` 助手模型化生产判定，断言从"整数除法恒等式"改为真正验证
最大合法值接受 / 超一单位拒绝 / 大但可表示因子接受 / 边界可表示。

第一版用 `unsigned __int128` 求精确乘积，MSVC 直接 `error C4235` 拒绝该扩展；改用除法判定
（`patches_per_output > UINT64_MAX / sizeof_patch / output_count`），全程不求值溢出表达式。

**测试第 10 节补强**（复核第三部分）：原先只验证 `SourceOnly` 通过，没写 volume、没重路由。
现在完整跑 8 步序列：A→B 建立 → 解除路由（`output_sub_index = -1`）→ 对未路由 patch 暂存
volume → 释放 B → 再次读写 → A 重路由到 C → 断言 C 收到的是暂存值 0.5 而非默认 1.0 →
需要 destination 的操作仍被拒绝。反例组同步更新，证明旧规则在该序列下确实丢失暂存值。

**遗留：**

- 仍是**独立模型**，不链接 `ngs.cpp`，证明逻辑而非生产调用
- 未推 PR：远端 #4576 当时仍停在 C41 `d8efc044`（**后于本轮末尾经用户声明推送至 `1ded0f91`**）

---

---

## R37 复核响应 —— 状态区分、构建可审计、统计重算

### 五种状态分开记录

复核指出我把「改了工作树」和「已进交付物」混着写。现在这些状态一律分开陈述，
完整表格在 [`docs/build-summary-r37.md`](build-summary-r37.md)：

| 状态 | 本轮实际 |
|---|---|
| 本地工作树已修改 | 是，随后已提交 |
| 已纳入预审补丁 | **是**，C42 + 合并补丁重新生成，42/42 校验通过 |
| 已构建 | **是**，从干净树全量重建，`BUILD_EXIT=0` |
| 已实机验证 | **是**，C 包与 A+C 包各一轮，用户报告通过 |
| 已推送上游 | 当时**否**；本轮末尾经用户声明推送，现为 C42 `1ded0f91` |

### 复核第五部分：构建记录不可审计（已修）

复核指出：R37 记录的版本串是 `4591-d8efc044`，却声称构建时包含未提交的工作树修改。
这个矛盾成立且重要 —— `cmake/version.cmake` 用 `git rev-parse HEAD` 取版本，
工作树改动**不进版本串**，所以那条记录既不能证明构建了什么，也无法让他人复现。

修正：

- 两处修复提交为 C42 `1ded0f91`，`pr-c-ngs` 从 R33 的 `d8efc044` 前移到它
- 从**干净工作树**（`git status --short` 为空，日志第 7 行）全量重建
- 版本串变为 `Vita3K v0.2.1 4592-1ded0f91-erobug/pr-c-ngs`
- 完整命令、`BUILD_EXIT=0`、对象清理、测试与格式检查结果写入
  [`docs/build-summary-r37.md`](build-summary-r37.md)

### 复核第四部分：文档统计全部重算（已修）

**不再手工猜测数字**，全部以实测为准：

| 项 | 旧值 | 实测值 |
|---|---|---|
| 全套断言数 | 494（更早写 478） | **508** |
| `patch_lifecycle_test` 断言 | 40 | **56** |
| A 线改动 | +888 / −50 | **+1175 / −52** |
| C 线改动 | +3364 / −228 | **+3663 / −229** |
| C 线提交数 | 41 | **42** |
| 当前轮次 | R36 | **R37** |

`tests/README.md` 的 478 / 26 项两处、README 的 PR 统计表、badge 全部同步。
badge 里「A 单独构建未完成」的暗示也去掉了 —— R36 已有 A 独立构建记录。

### 复核第四部分：R34 的推断句（已撤回）

`docs/current-task.md` 里仍留着这句：

> 实机语音正常 ⇒ guest 没有按声明的 24 kHz 播放这些样本

这是从一条实机观察推出的结论，证据不足，此前已在 CHANGELOG 更正但正文没改。
现在替换为：

> 当前 pass-through 配置有实机正常播放证据，但这不足以判断 guest 是否使用
> `DecoderQuery::SAMPLE_RATE`。相关 Major 仍然未决，需要进一步研究播放链。

并补一句：保持直通是因为它是唯一有实机正常播放证据的配置，**不是**因为它被证明正确。

### 复核第六部分：AAC 采样率 Major 保持未决

不为了清空审查列表而关闭。#4576 的 `l-xM7CFLQR` / `l-xM7CFLQX` 保持 unresolved。
已知事实与未知边界见 build-summary 第五节。

---

---

## R34 —— 回退：把 AAC 的速率转换撤了，语音恢复

R33 按预审的 Major 把重采样器的输入侧改成"解码器实际速率"，输出侧保持声明速率。结果是
**实机语音完全消失**。

### 为什么

我按"解码器报的速率比声明高（SBR 翻倍）"来设计，但没有考虑反方向。如果解码器报的速率比
guest 声明**低**，转换就是升采样：样本数翻倍，超出 guest 按声明尺寸算出的 PCM 预算，
容量检查拿不到任何一块可交付的音频——语音就没了。

这和 R30/R31 那两次是同一个教训的第三次：**改一个数值的来源之前，先确认它在这个方向上的
取值范围**。前两次是精度，这次是方向。

### 处理

- 回退 `configure_resampler()` 到直通（输入输出都用声明速率），保留 R33 的另外三条修复：
  ATRAC9 的 `flush()` 失效、排空写满一槽后继续下一个槽、MP3 前导零。
- 在 `send()` 里加了一条**一次性日志**，把决定这个问题的真实数据打出来：

  ```text
  AAC stream: declared {} Hz / {} ch, decoder reports {} Hz / {} ch, {} samples/frame.
  ```

  预审说"仓库里看不出硬件用哪种行为"，那么就把运行时的事实记下来再决定，而不是再用一次
  推理去替代测量。

### 验证

- A+C `4612-ed130dc0`：实机语音**正常**（用户报告）
- A 线上这一轮的编译在 A+C 构建里一起验证，`BUILD_EXIT=0`
- 测试数不变（475），因为只改生产代码，没有新增断言

### 诊断日志的作用域（R34 复核第 1 条，已修）

原实现用的是函数内 `static std::atomic<bool>`——整个进程一个标志位，第一个 decoder 打印之后，
其它 decoder、后续游戏、同一 decoder 的新 stream 都不会再打印，和"每个 stream 一行"的注释不符。

改为 `AacDecoderState` 的成员 `stream_info_logged`，在 `flush()`（新 stream 的起点）重置。用普通
`bool` 而不是原子量：调用方对整次解码操作持有 `codec_mutex`，和 `output_capacity` 等 per-call
状态用的是同一把锁。

### 更正：R33 的方向说错了（R34 复核）

R34 曾把静音解释为"升采样、样本数翻倍、超出预算"。日志显示解码器报 **48000 Hz**、guest 声明
**24000 Hz**，而 R33 配置的输入侧正是 `frame->sample_rate`，也就是 **48000 → 24000 的降采样**，
样本数**减半**，不是翻倍。那个解释不成立，撤回。

代码级的记录（`git show 0de85c93:vita3k/codec/src/aac.cpp`，第 107-110 行）：

```cpp
const int alloc_ret = swr_alloc_set_opts2(&fresh,
    &out_layout, AV_SAMPLE_FMT_S16, out_sample_rate,   // 24000，声明值
    &in_layout,  AV_SAMPLE_FMT_FLTP, input_rate,       // 48000，frame->sample_rate
    0, nullptr);
```

输入 48000、输出 24000，方向是降采样；`receive()` 里的 `produced` 因此从 2048 降到约 1024。
现在能确定的只有事实，不含原因：

- 直通时语音正常（实机，`4612-ed130dc0`）；
- 降采样时语音消失；
- 降采样让每包交付的样本从 2048 变成约 1024，而 guest 是按 `pcm_size_max`（按 2048 样本/帧算）
  请求的。它拿到半个帧之后怎么处理、会不会把这一包当成"未交付"从而丢音，**没有证据**。

这条 Major 保持**未决**：既不宣布已被推翻，也不再拿推理当结论。

### 运行期数据（决定这条 Major 是否成立）

R34 包实机跑出来的那一行：

```text
AAC stream: declared 24000 Hz / 1 ch, decoder reports 48000 Hz / 2 ch, 2048 samples/frame.
```

也就是说：guest 声明 **24 kHz / 单声道**，解码器实际产出 **48 kHz / 双声道 / 每帧 2048 样本**。

- 2048 个样本按 48 kHz 播 = **42.7 ms**，正是这段音频的真实长度；
- 2048 个样本按 24 kHz 播 = **85.3 ms**，才是"半速"。

实机语音**正常**。这只能说明"直通时播放链是正常的"，**不能**推出 guest 完全不使用声明速率——
它可能用于缓冲估算而不是播放时钟。预审那条 Major 的前提是否成立，仍然是未决项。

### 结论与未决

- 保持直通：这是唯一被实机证实的配置。
- 那条 Major 保持未决，不宣布推翻。转换被实机否决是事实，但"为什么静音"没有查清。
- 日志行保留，并已改为 decoder 实例级、在 `flush()` 时重置（R34 复核的第 1 条），所以每个
  stream 都会留下自己的三个数，后续遇到半速可以直接判定。

## R33 —— 第十二轮：一条 Major 是"报告的速率不是样本的速率"

R32 推送后，两个 PR 各出了一条 minor；A 线随后又来了一轮，多出 1 Major + 2 Minor。四条都是真的。

### 1. HE-AAC 的采样率描述不了它自己的时长（A 线，Major）

`configure_resampler()` 把**声明速率**同时当作输入和输出，于是解码出来的样本原样通过——不管
libavcodec 实际以什么速率产出。而 `get(SAMPLE_RATE)` 报告的是声明速率。

guest 声明 24 kHz 核心速率、流却是 48 kHz SBR 时：2048 个 48 kHz 样本被当作 24 kHz 交出去，
guest 播 85.3 ms 的样本来听 42.7 ms 的声音。**这正好就是最初那个"语音半速"的形状**。

修法：输入侧用 `frame->sample_rate`（真实速率），输出侧钉在声明速率，`send()` 在声道或速率
变化时重建重采样器。本来就等于声明速率的流仍然 1:1 通过，行为不变。

实测（`mp3_frame_size_test.cpp`，真实 swresample）：

```text
pass-through: 85.3 ms of samples for 42.7 ms of audio
converted 2048 samples of 48000 Hz input to 1008 + 16 tail = 1024 samples at 24000 Hz
emitted duration: 42.7 ms (audio is 42.7 ms)
```

### 2. `flush()` 之后仍能收到 flush 前的 PCM（A 线，Minor）

`Atrac9DecoderState::flush()` 重置了解码器，却让 `result` 保持可读。send → flush → receive 之间
没有新的 send 时，`receive()` 会把调用方刚刚要求丢弃的 PCM 交回去。新增 `result_ready`：
`flush()` 清掉，`send()` 成功时置位，`receive()` 为假时报 0 样本。尺寸查询仍然报告帧长，
因为它问的是"需要多大空间"。

### 3. 填满一个槽就结束整个 DecodeNFrames（A 线，Minor）

预发送排空写满了当前槽、backlog 仍未排空时，代码 `break` 出整个调用，剩下的槽一个没用。
改为：排空确实写入了 PCM 就 `continue` 到下一个槽；一点进度都没有时仍然结束调用。

### 4. clamp 在零时长点上分不清"进位"和"已流逝"（C 线，Minor）

上一轮为了让亚样本进位跨过 instant 点，不再在零时长点清计数器。但 guest 可以通过
`sceNgsVoiceLockParams` 把当前点的时长改成 0，此时计数器里装的是**这一段的已流逝时间**
（500 ms 就是 24000 个样本），带进下一段会让 t = 5 被钳到 1，整段斜坡被跳过。

两者用大小就能区分：真正的进位总是小于一个样本（走位是一次加一个样本、到达终点就完成）。
所以小于 1 个样本保留，否则丢弃。

`envelope_segment_test.c` 第 9 组：24000 样本被丢弃、衰减从 1.000000 开始；0.6 样本的进位保留。

### 验证

- A：`docs/build-logs/R33_build_summary.txt`，`BUILD_EXIT=0`，版本 `4563-0de85c93`
- C：`BUILD_EXIT=0`，版本 `4591-d8efc044`
- A+C：`BUILD_EXIT=0`，版本 `4610-137076b2`
- 测试：18 个套件、475 条断言，全过
- 格式：6 个改动文件 `clang-format --dry-run --Werror` 干净

### 交付纪律修正

C 的交付包曾经有 186 个文件：构建目录里的 exe 被直接运行过，于是 `cache/shaders/`、`config.yml`、
根级 `gui-configs/` 一起进了包。`_pack.bat` 现在**在复制前先清理源目录**的运行期产物，
所以"顺手在构建目录里跑一下"不会再污染下一次交付。`data/gui-configs` 是发行数据，不动。

## R32 —— 第十一轮：Major 是一条被 assert 掩盖的路径

推完 R31 之后 CodeRabbit 给了四条：A 线 1 Major + 2 Minor，C 线 1 Minor。四条都是真的。

### 1. AAC 构造只靠 `assert` 保证解码器已打开（A 线，Major）

`avcodec_open2()` 的返回值只被 `assert(err == 0)` 看过。Release 定义 `NDEBUG`，`assert` 被编译掉，
于是这条失败路径在发布构建里根本不存在保护。

`is_usable()` 当时只看重采样器。重采样器在同样的 layout 和 rate 下**是可以配置成功的**，所以
「打开失败 + 重采样器成功」会被判成可用解码器，创建导出把它注册给 guest，第一次解码就把帧送进一个
从未打开的 context。

评审举的例子是 192 kHz：FFmpeg 7.1.2 拒绝 AAC 在该采样率初始化，而单声道重采样器能过。我把这条
做成了**可执行证据**——`mp3_frame_size_test.cpp` 里直接调 `avcodec_open2()`：

```text
AAC open at 48000 Hz (the declared rate)     -> ok
AAC open at 192000 Hz (rejected by FFmpeg)   -> error
```

修法：打开失败就记日志、把 `resampler_broken` 置位并直接返回。`swr` 保持 null，`is_usable()` 因此
为假，创建导出在注册前就拒绝这个句柄。

### 2. 排空累积后无条件 continue，把剩余空间丢了（A 线，Minor）

预发送排空把 backlog 清空后，代码无条件 `continue`。`sceAudiodecDecode` 只有一个槽，所以这一次调用
直接结束，`es_size_used == 0`——即使槽里还有空间、guest 也递了一个包。

评审给的算术：单声道 AAC、1536 字节预算，1024 样本的帧（2048 字节）留下 256 样本（512 字节）排队；
下一次调用把这 512 字节排掉，还剩 1024 字节可用。

修法：排空后重算 `frame_used`（`drain_pending()` 内部的写入不会更新它）与剩余空间；装不下一个交错
样本就继续跳过发送，装得下就落到下面的发送门。

### 3. 声明的声道数被包改变后句柄卡死（A 线，Minor）

发送前的门读的是**实时**声道数。单声道句柄收到立体声包时，门在 layout 仍是单声道时放行，`send()`
期间 layout 变成立体声；此后每帧都要 2304 字节，而预算是 1152，`receive()` 不再交付音频，包却已经
被消耗，`ClearContext` 又不恢复 layout——句柄一直不出声。

修法：`send()` 先读包自己的声道模式（第 4 字节高两位，11 = 单声道，其余为双声道），比句柄创建时
的 `declared_channels` 更大就在消耗前拒绝。声明更少的包不拒——那个方向不会溢出预算。

### 4. instant 点丢掉了亚样本进位（C 线，Minor）

`process()` 开头的 clamp 用当前点的时长做上界。零时长点的上界是 0，于是计数器被清零——但那一刻
计数器里可能还留着越过上一段末端的**亚样本进位**，它属于 instant 点之后的那一段。

评审的例子：44100 Hz 下线性点 `(74ms,1) (0ms,1) (1ms,0)`，3264 个样本后进位约 0.6 个样本。粒度 64
时这个进位被丢掉，衰减首样本增益是 1.0 而不是 0.98639458；粒度 128 时 instant 点在同一块内被消费，
所以差异取决于块边界落在哪。

修法：零时长点不碰计数器；静止状态在走完点表时会显式清零，不会留陈旧位置。

`envelope_segment_test.c` 第 8 组把计数器种在 instant 点的 0.6 上，两种形状各渲染一个样本：
**0.986395 / 1.000000**，与评审给的数字一致。

### 复核：两条"仍未修复"其实已在 `3381d75` 里

第二轮复核指出 AAC 仍只有 `assert`、排空后仍无条件 `continue`。它读到的是 `main` 的 **`949b70d`**
——R31 推送那个提交，比本轮修复早一个。证据：

```text
git show 949b70d:patches/fix-a-aac.patch | grep -c "AAC decoder failed to open"   -> 0
git show 3381d75:patches/fix-a-aac.patch | grep -c "AAC decoder failed to open"   -> 1
git show 949b70d:patches/fix-a-aac.patch | grep -c "remaining_now"                 -> 0
git show 3381d75:patches/fix-a-aac.patch | grep -c "remaining_now"                 -> 2
```

两个 head 下 `assert(err == 0)` 都出现 2 次，但性质不同：在 `3381d75` 里它是被删掉的一行
（`-    assert(err == 0);`）加 mp3 里一处无关的上下文，AAC 那条已经被 `if (err < 0)` 取代。

**这轮仍然做了实质补强**，因为复核提的两点要求原测试确实没满足：

1. **AAC 要证明的是"合取"而不是"单个事实"**。原测试只证明 FFmpeg 在 192 kHz 拒绝打开。
   现在测试真的建一个 192 kHz 单声道重采样器，实测两者同时成立：

   ```text
   at 192000 Hz: avcodec_open2 ok=0, swr_init ok=1
   ```

   这正是让死 context 通过 `is_usable()` 的组合。随后用两个决策模型对比：
   旧 `usable = swr_ok` 会把死 context 判为可用，新 `usable = open_ok && swr_ok` 拒绝。

2. **排空后的四类情形**已补齐：排空且有空间（消费）、排空但空间不足（不消费）、backlog 仍pending
   （不消费，保留原 `break`）、`DecodeNFrames` 多槽（前一槽排空后下一槽仍可用）。

3. **失败路径的资源释放**已核对：`AacDecoderState` 的析构释放 `frame` 与 `swr`，`context` 由基类
   `DecoderState::~DecoderState()` 里的 `avcodec_free_context()` 释放。提前 return 不泄漏，
   `swr` 默认就是 `nullptr`，`swr_free(nullptr)` 是空操作。

### 验证

- A：`docs/build-logs/R32_build_summary.txt`，`BUILD_EXIT=0`，版本 `4561-62267fea`
- C：`BUILD_EXIT=0`，版本 `4590-afee8bab`（4590 − 4589 = 1）
- A+C：`BUILD_EXIT=0`，版本 `4605-a02e6476`（4605 − 4604 = 1，merge 提交）
- 测试：18 个套件、458 条断言，全过
- 格式：改到的 5 个文件 `clang-format --dry-run --Werror` 干净

### 遗留

第 1 条值得记：`assert` 在 Release 里等于没有，而「另一半检查通过」会让缺失的那一半看起来没问题。
写 `is_usable()` 时只看重采样器，正是把「能配置重采样器」当成了「解码器能用」。

## R31 —— 第十轮：三处 minor，一处是真的会卡死

R31 的评审只给了三条 minor，但第一条不是小事。

### 1. 长 envelope 段永远到不了终点（C 线，`envelope.cpp`，确认）

`state->fPosition` 是 guest 可见状态块里的 float32。原代码每个样本 `fPosition += ms_per_sample`。48 kHz 下步进是 0.0208 ms，而 fPosition 一旦超过 524288 ms，一个 ulp 就是 0.0625 ms——加法直接舍回原值。

评审给了一个独立的 GCC 算术探针：从 0 开始加 `0.0208333f`，第 22805200 次之后停在 524288。100 ms 的对照在 4800 次后到达终点。

后果：一个 `uMsecsToNextPoint = 1000000` 的线性点，增益停在约 0.524，永远到不了目标，段永远不结束。

**这和上一轮释放斜坡踩的是同一个坑**，答案也一样：用 double 记样本数，位置由计数推导。新增 `segment_samples_done`；`fPosition` 继续接收它一直收到的值，guest 布局不变。完成判定改用计数而不是 float。计数器在段完成时按溢出量重算，保证跨段的余量不丢；在重播、静止、点表走到末尾时都随位置一起清零。

`envelope_segment_test.c` 新增第 6 组：把**修复前的 float 累加**和计数模型并排跑到 48000000 个样本。float 模型停在 524288、增益 0.5243；计数模型到 1.0000。100 ms 的段两边都照常完成。旧实现留在测试里，是为了让这条用例能证明差异，而不是断言一个看不出对错的常数。

### 2. ATRAC9 的 `receive()` 注释写错了（A 线，`state.h`，确认）

注释写「hands out one whole superframe per receive()」，实现每次 `memcpy` 的是 `frameSamples`。`AT9_SAMPLE_PER_SUPERFRAME` 这个查询存在本身就是因为两者不同。改成「one frame per receive()」，并说明按 `get_max_frame_samples()` 算的是**一次 receive 的容量**。

### 3. MP3 版本不匹配时，报成功但一个字节 PCM 都没写（A 线，`mp3.cpp`，确认）

guest 建解码器时声明 MPEG 版本，PCM 预算随之确定（MPEG-2/2.5 每声道 1152 字节，MPEG-1 每声道 2304 字节）。FFmpeg 却是按**码流自己的头**解码。

于是一个按 MPEG-2 建的 mono 句柄收到一个 MPEG-1 包时：预检用的是声明尺寸（576 样本 → 1152 字节），必然通过；FFmpeg 解出 1152 样本（2304 字节）；`receive()` 发现放不下，跳过拷贝，**却仍然把 `frame->nb_samples` 报给调用方并返回 true**。guest 得到「成功、ES 已消耗、零 PCM」。

修法按评审的第一条建议走：在消耗之前拒绝。`send()` 解析包自己的头，样本数超过本句柄的 `max_frame_samples` 就直接返回失败，`es_size_used` 清零，ES 留给调用方。`receive()` 保留一条硬错误：真到了放不下那一步，报 0 样本并失败，而不是报一个没写过的样本数。

`codec_partly_decode_test.cpp` 新增 `test_mp3_header_mismatch`，新旧两种形状并排：旧形状报成功、写 0 字节、报 1152 样本；新形状拒绝、不消耗、不报样本。匹配的包和更窄的包照常通过。

### 4. clamp 的上界又被 float 截了一次（预审发现，我自己的修复里）

第 1 条改完，`process()` 开头那段 clamp 仍然经过 float：

```cpp
const float current_segment_len = static_cast<float>(...uMsecsToNextPoint);
std::clamp(logical->segment_samples_done, 0.0,
    static_cast<double>(current_segment_len) / ms_per_sample_double);
```

`0x8000007F`（2147483775）转 float 是 2147483648，**比真实长度短 127 ms**。48 kHz 下是 6096 个样本。
clamp 每个处理块开头都执行一次，而一块推进远小于 6096 个样本，于是计数器每次都被钉回这个截断值，
位置永远到不了真正的终点——用「上界」把第 1 条刚修好的卡死又造了一遍。

改成把原始 `uint32` 直接转 `double`，不经过 float。

**为什么第 6 组没抓到**：它只反复调用 `advance_sample()`，没有模拟生产代码在每个处理块开头的
clamp。这正是「测试模型漏掉一条生产路径」的又一次。新增第 7 组专门跑跨块路径：把计数器种在
截断上界略下方，然后整块推进 64 次——float 上界永不完成，精确上界完成。实测打印：

```text
length 2147483775 ms, as float 2147483648 ms (short by 127 ms)
that gap is 6096 samples at 48000 Hz
after 64 blocks: exact completed=1, rounded completed=0
```

### 5. A10 的测试证据不够直接（预审指出）

`test_mp3_header_mismatch()` 是纯模型，没有真正用真实帧头走一遍解析。补在
`mp3_frame_size_test.cpp`——那个文件本来就在构造真实 MPEG 码流并用 FFmpeg 解码：

- 把 `get_mp3_frame_samples()` 的映射（同样的校验、同样的表）套在 `frame_header()` 造出的**真实 4 字节头**上：
  MPEG-1 → 1152、MPEG-2 → 576、MPEG-2.5 → 576、无同步字 → 0、3 字节 → 0。
- 再用真实单声道 MPEG-1 码流测出实际解码结果：

```text
declared MPEG-2 (576, 1152 bytes): frames=8  max nb_samples=1152  admitted=0
declared MPEG-1 (1152, 2304 bytes): frames=8  admitted=8
```

这就是缺的那一环：不是「假设会溢出」，而是 FFmpeg 确实解出 1152 个样本、声明式预算确实一个都不放行。

### 验证

- A：`docs/build-logs/R31_build_summary.txt`，`BUILD_EXIT=0`，版本 `4560-072badf2`
- C：同上，`BUILD_EXIT=0`，版本 `4589-58757cb5`（4589 − 4588 = 1，与 clamp 修复那一个提交相符）
- 测试：18 个套件、427 条断言，全过
- 格式：两个 PR 改到的 4 个文件 `clang-format --dry-run --Werror` 干净
- 推送（2026-12-11 13:54 本地）：A10 `072badf2` → #4577，C39 `58757cb5` → #4576
- 实机：R31 预审版本通过（用户报告）；构建通过不代表实机通过，两者分别记录

### 遗留

三处又都是「上一轮或上一版引入的代码」。第 1 条尤其值得记：同一个 float 精度地板，释放斜坡在 R30 修过一次，段推进却留着——修一处时没有检查同一文件里有没有同样的形状。

## R30 —— 第九轮：三处都是前一轮新写的代码（已构建，已实机通过）

R30 预审阅（`Vita3K_Audio_Fixes_R30_PreReview.md`）给了三条，三条全部落在**上一轮（R29）自己引入的代码**上。这是这个项目里反复出现的规律：修复本身是下一轮的靶子。

实机结果：C 单线 `4587-106d3624` 在《遥かなる時空の中で3 Ultimate》下语音与 BGM 正常。

### 1. `int32_t` 截断把释放时长算成负数（确认）

`envelope.cpp:339` 里我写的 `const int32_t total_ms = params->uReleaseMsecs;`。`uReleaseMsecs` 是 `SceUInt32`，任何大于 `INT32_MAX` 的时长都会截断成负数，除数变负，斜坡方向整个反过来。

改成 `int64_t`，`envelope.h:102` 的 `release_last_total_ms` 同步放宽。新增的边界用例覆盖 `0x7FFFFFFF`、`0x80000000`、`0x80000001`、`0xFFFFFFFF` 四个值，各自验证分母为正、不会在第一个样本就结束、起点接近满增益、以及最终能到静音。

### 2. `cancel_pending_release` 没有复查快照安全性（确认）

`scheduler.cpp` 在 `voice_lock` 之后加上了状态复查：不在 `ACTIVE` 或 `FINALIZING` 的 voice 直接跳过，不再往下 `memset(voice->products, …)`。

原因是更新循环走的是队列快照。`sceNgsVoiceInit` 会把 voice 从真实队列里摘掉、清掉暂停标志，但快照里那个指针还在，于是后面的迭代仍然会跑模块链、给一个 guest 已经交还的 voice 投递音频块。

### 3. `!finished` 那道门是 R29 自己加的（确认）

`scheduler.cpp:349` 从 `!finished && !release_owned` 收紧成只要 `!release_owned`。

旧条件把「player 报告完成」当成了释放已经处理过的证据。可是 player 发布最后一块并返回 true 的那一次调用，恰好是普通 PCM 在 key-off 之后漏出去的最短路径——没有释放所有者推进斜坡，那块就该被扣住，与 player 报没报完成无关。

### 验证

- 构建：`R30c_build.log`，`BUILD_EXIT=0`
- 测试：18 个套件、392 条断言，全过；`run-negative-control.bat` 在回退三处修复的副本上失败 16 条，确认新用例真的锁住了这三处
- 打包：138 个文件、96,636,861 字节，exe `4587-106d3624`，SHA-256 `d00cb74e6c8a5cee`
- 实机：通过

### 遗留

第九轮的教训是「新代码即下一轮靶子」。读每一处新写的外部状态时，三个问题：谁拥有它、要不要锁、能不能被重置。R30 这三条恰好各占一个：我引入的窄化、我加的没有复查快照的能力、我上一轮加的门。

---

## R29 —— 第八轮：语音卡顿的根因不在 NGS 层（已实机通过，已推送）

这一轮最重要的一条与代码无关：**《Kiniro no Corda》的语音半速和卡顿，走的是
`sceAudiodecDecode` → 游戏混音 → `sceAudioOutput` → SDL 这条路，根本不经过 NGS 的 player buffer。**
在此之前我一直按 NGS 方向查，方向就是错的。BGM 正常而语音不正常，也正是因为两条路不同。

### 1. AAC/HE-AAC 的 SBR 输出容量（确认）

HE-AAC 的 SBR 把频带上翻一倍，解码出来的样本数是标称的两倍。按 AAC-LC 的容量分配，后半段会被截掉或写越界。容量按实际输出算。

### 2. PCM 的 `swr_convert()` 返回长度（确认）

`swr_convert()` 返回的是**每个通道**写入的样本数，不是总样本数。当成总数用，缓冲区只写一半——听感上就是音量减半、断续。

### 3. MP3 帧长要按版本区分（确认）

MPEG-1 Layer III 每帧 1152 个样本，MPEG-2/2.5 是 576。写死 1152 会让 MPEG-2 流每帧多算一倍。

### 验证

- 构建：`docs/build-logs/R29_build_summary.txt`
- 测试：18 个套件、328 条断言
- 打包：138 个文件
- 实机：A+C 合并 `4596-9537181d` 语音与 BGM 正常

### 遗留

OGG/Vorbis 的问题记为「不是我们的 bug」——Vita3K 的 OGG 解码器是独立实现，不在这次范围内。

---



R28 到 R29 这一段时间里，`tests/README.md` 一直写着 336 条断言（R27 的数字），`docs/CHANGELOG.md` 的顶部停在 R28，`docs/build-logs/` 缺 `R30_build_summary.txt`，README 徽章停在「R28 verified / R29 pending」。这些是 R30 预审阅点出来的，本轮一并补齐。

## 说明：R30 补齐了 R28 之前遗留的文档缺口

R28 到 R29 这一段时间里，`tests/README.md` 一直写着 336 条断言（R27 的数字），`docs/CHANGELOG.md` 的顶部停在 R28，`docs/build-logs/` 缺 `R30_build_summary.txt`，README 徽章停在「R28 verified / R29 pending」。这些是 R30 预审阅点出来的，本轮一并补齐。

---

## R28 —— 预审三条，以及打包一直在携带生成文件（自己发现）

`Vita3K_Audio_Fixes_R27_PreReview.md`给了三条。两条是文档与实物不符，一条是我写的注释把证据说得比实际强。

### 1. `tests/README.md` 源文件数错了（确认）

开头写 `Seventeen sources: fourteen that assert, and three probes`，但表格列了 18 行、磁盘上也是 18 个文件。

实测方式不靠表格也不靠 `grep` 猜断言宏（我第一次的 `grep -E "\[PASS\]|assert|CHECK\("` 把 6 个真断言文件误判成 probe，因为它们用自己的计数宏），而是数 `_suites\` 里每个套件的 `[PASS]` 行：

```text
PASS=0  (probe):      3
PASS>0  (asserting): 15
```

与 `84 + 252 = 336` 完全对上（15 个断言套件共 252 条，加 boundary 的 84 条）。改为 `Eighteen sources: fifteen that assert, and three probes`。

### 2. CHANGELOG 的 R27 遗留状态过期（确认）

写着「两组干净全量构建与实机验证待做」，但 `R27_build_summary.txt` 已经记录两组构建成功、且两个包都已通过实机测试。

根因是把两件不同粒度的事合写成一个「待做」：构建是我做得到的，实机验证是用户做的。拆开写之后，两条都可以独立对照实物核对。

### 3. `init_info->size` 的信任边界（确认，且是我写错了）

注释原写「the one quantity already trustworthy here」和「guest memory the guest actually has」，暗示这个 size 已经被上层验证过。实际不是：

- `sceNgsRackInit`（`SceNgs.cpp:547-549`）只判指针非空；
- `init_rack` 全函数内**没有** `is_valid_addr_len` 或 `valid(mem)` 调用；
- 整个 `SceNgsUser` 导出层都没有范围校验；
- `Ptr::get()`（`mem/ptr.h:57`）直接用 `page_table[addr / KiB(4)]`，也不验证。

对比：`SceVideodecUser.cpp:213/216/230/240` 和 `SceSysmem.cpp:174` 都用 `is_valid_addr_len` 做过这种校验，说明项目里这是惯例，只是 NGS 没做。

因此这个防护证明的是「**不超过声明的容量**」，不是「声明的这段范围都是有效 guest 内存**」。两者不是一回事，原来那两句把它们混了。

**本轮只改注释，不加校验。** 理由：加范围校验是行为变更（会把一些原本“越界但不崩”的调用变成返回错误），与 C31 的算术防护是两件独立的事，不应在一个已经实机通过的修复里附带改行为。已记入遗留。

### 4. 打包一直在随身携带三个生成文件（本轮自己发现）

这是这轮最应该发现、却一直没发现的事情。我一直把 `config.yml`、
`gui-configs\apps-cache.xml`、`gui-configs\CurrentSettings.ini` 当作发行物的一部分，
每轮从旧包里抄过来。**它们不是。它们都是程序第一次运行时自己生成的。**

代码依据：

| 文件 | 生成位置 |
|---|---|
| `config.yml` | `config.cpp:361` 首次启动时 `serialize_config()`；`config.cpp:529` 之后每次 CLI 参数变化重写 |
| `gui-configs\apps-cache.xml` | `apps_list.cpp:396` `save_apps_cache()` → `write_apps_cache_file()` |
| `gui-configs\CurrentSettings.ini` | QSettings 组 `"CurrentSettings"`，定义在 `gui_settings.h:28` |

上游也从不发布它们：`CMakeLists.txt:331-345` 的 install 规则只安装
`shaders-builtin`、`icons`、`data`、`translations`。

实测确认（空目录里放一份完整构建产物，启动 5 秒后杀掉）：

```text
启动前  138 个文件
启动后  新增 config.yml (4,612 B)
          新增 gui-configs/apps-cache.xml (6,084 B)
          新增 gui-configs/CurrentSettings.ini (33 B)
```

三个文件全部自动出现，而且生成的 `apps-cache.xml` 与我一直在传的那份内容一致
（都是那几个 `PCSG` 条目）—— 因为它们本来就是同一份游戏库扫描结果。

两个实际后果，都真实发生过：

1. **上一轮就因此少打了 3 个文件而不知道**。用户测完就删包，我的脚本去旧包取
   配置失败，却继续跑，得到一个 138 文件、看上去正常的包。
2. **传 `config.yml` 就是把别人的设置传给了测试者**。里面是具体路径和渲染器选择，
   测试者的环境被静默覆盖。而且一旦包被玩过，`cache\shaders\`、`shaderlog\`、
   `texturelog\`、`vita3k.log` 就会跟着进来（某轮因此带了 37 个陈旧 shader）。

所以 `_pack.bat` 改成：**只拷构建输出，不拷任何旧包的任何东西**，并且主动删掉
`cache`/`shaderlog`/`texturelog`/`cheats`/`patch`/`config.yml`/`gui-configs`/`vita3k.log`，
最后断言文件数为 **138** 并与 `bin/Release` 逐项相同。

不变量从 141 改为 138，建议下一轮开始用 138 对账。另一个副产品：
交付包现在是真正的首次启动环境，它能启动就顺便证明了自带生成路径没坏。

### 一个需要记下的非确定性

同一个 commit、同一套源码，两次全量构建出的 exe **尺寸完全相同、SHA-256 不同**：

```text
第一轮 C  33,349,632 B  C4206C79...
第二轮 C  33,349,632 B  D59D6218...
```

原因是 PE 头的 `TimeDateStamp`，实测为本次链接时刻（10:44:46 UTC）。

这意味着 **exe 的 SHA-256 不能用来判断两次构建是否等价**，能用来对账的是
字节尺寸加版本串。之前几轮“两次 exe 尺寸相同”的推论仍立，但推不出“字节相同”。


### 验证

| 项 | 结果 |
|---|---|
| `clang-format --dry-run --Werror` | 退出 0 |
| 单个 obj 重编译 | `NINJA_EXIT=0` |
| C 全量构建 | `BUILD_EXIT=0`、`[515/518]`、零新增警告 |
| A+C 全量构建 | `BUILD_EXIT=0`、`[511/512]`、零新增警告 |
| 全套测试 | 336 PASS / 0 FAIL |

一个容易错的点：这个树是 `Ninja Multi-Config`，`build.ninja` 只 include `impl-Debug.ninja`，
单个对象要用 `-f build-Release.ninja` 且 target 要写完整路径，否则 ninja 把它当未知目标
——不报错，直接输出 `no work to do`。我第一次就被这个骗过去了。

### 遗留

- **NGS 导出层不做范围校验**：`info->data` / `info->size`、patch 指针等均直接信任 guest，
  而 `SceVideodecUser.cpp:213/216/230/240` 和 `SceSysmem.cpp:174` 都用 `is_valid_addr_len` 校验过。
  这是横跨多个导出的一致性问题，不属于 C31 的算术修复，留作单独议题。
- `vita3k/ngs/src/ngs.cpp:1028` 的 `sys->racks().resize(parameters->max_racks)` 仍是同一类
  无界 `resize`（R27 已记）。
- 两个包的实机验证：✅ **均通过**（C `D59D6218` / A+C `4E1B0658`，用户判定「通过」）。

## R27b —— 一句注释的区分，以及它为何需要重建两个包

R27 实机通过后，用户提了一条改动：`ngs.cpp` 里那句 `84+72 = 156` 应该明说它是
**参数缓冲**的和，而不是 `sizeof(Voice)`。这个区分有实际价值：R27 自己就是把 `sizeof(Voice)`
错写成 152 而引出一整串错误断言的，同一个文件里一个没标明的 156 很容易被
当成同一种东西。

### 改动

只改了一行注释，没动代码：

```cpp
// is 84+72 = 156 bytes of parameter buffers (that pair, not sizeof(Voice)), and 156 is a multiple
```

行宽保持在 100 列以内（`.clang-format` 设了 `ColumnLimit: 0`，不会重排注释，
`--dry-run --Werror` 退出 0）。

### 为什么必须重建两个包

`cmake/version.cmake` 把 `git rev-parse --short HEAD` 编进二进制，所以 amend C31（`8b47e5e6`
→ `9d2113bb`）后，两个已通过实机测试的 exe 里嵌的是旧哈希。不重建就会出现
「包自称来自某分支、实际是另一个提交」的情况，这比没包更坏。

修改后的两组：C31 `9d2113bb` → `4581-9d2113bb`；联合树重做合并 `f0deb4b4`
→ `4593-f0deb4b4`。提交数不变（4581 / 4593），amend 只换哈希。

### 验证

| 项 | 结果 |
|---|---|
| `clang-format --dry-run --Werror` | 退出 0 |
| 单个 obj 重编译 | `NINJA_EXIT=0` |
| C 全量构建 | `BUILD_EXIT=0`，`[511/512]`，2 条旧警告 |
| A+C 全量构建 | `BUILD_EXIT=0`，`[511/512]`，2 条旧警告 |
| exe 字节尺寸 | 33,349,632 / 33,358,848，与第一轮**完全相同** |
| 全套测试 | 336 PASS / 0 FAIL，18 个 runner 均退出 0 |

字节尺寸一致是这次改动最便宜的验证：只改注释就不应该动二进制，尺寸或警告数
一变就说明重建漂了。

### 一个打包缺陷（本轮发现）

两个新包一开始是以**已测试过的旧包**为基底复制出来的，结果文件数从 141
涨到 178：被玩过的包会多出 `cache\shaders\`、`shaderlog\`、`texturelog\` 和
`vita3k.log`，一并复制就把 37 个陈旧 shader 文件带进了交付。

当时的写法是「一律从 `build/ci-windows-msvc/bin/Release` 重新打包，只从旧包取 `config.yml` 和 `gui-configs\`」。
后半句是错的，**R28 已经取消** —— 见下一节。正确的不变量是 **138 个文件**，
并且它应当与 `bin/Release` 逐项相同；不同就说明打包被污染了。

---

## R27 —— RackInit 绕过尺寸查询的 `voice_count`、陈旧常量与一条自证的阈值断言（2026-12-10）

R26 复审（`Vita3K_Audio_Fixes_R26_PR_Combined_Review.md`）认可了尺寸查询的算术修复，提出三条：
`sceNgsRackInit` 可以绕过尺寸查询直接把极大的 `voice_count` 送进 `resize`；README / tests README
残留旧口径；除法阈值那条断言实际没有验证正数边界。

三条都成立。按复审清单逐项核实时，**另发现两处它没有提、但性质更严重的问题**：测试里的
`sizeof` 常量全是错的（因此那些断言是自洽而非生产验证），而复审给出的反例
`920,350,135` 在真实尺寸下**根本不成立**。

### 1. `init_rack` 的 `voice_count` 无上界（复审第 2 条，确认）

`sceNgsRackInit` 只校验指针（`SceNgsUser/SceNgs.cpp:547-549`），然后直接把
`description->voice_count` 交给 `init_rack`，后者执行 `rack->voices.resize(...)`
（`ngs/src/ngs.cpp:1218`）。实测（`_ri.cpp`，`CL_EXIT=0`）：

- `resize(2147483647)` 真的分配成功，**8.59 GB**；
- `-1` 转成 `18446744073709551615` 个元素，抛 `std::length_error` 穿出导出函数。

两者都发生在逐个 Voice 的 guest memspace 分配**之前**，所以后面那道「装不下就返回 false」
的检查根本没有机会执行。

**修复：** 在 `resize` 之前用此时唯一可信的量 —— 调用方自己的 buffer —— 定上界。
`MemspaceBlockAllocator::init(memspace_size)` 给出恰好 `init_info->size` 字节的单块，
每个 Voice 是 `align3(sizeof(Voice), 4)` 字节的独立分配，因此
`voice_count > init_info->size / align3(sizeof(Voice), 4)` 无论其它项怎么算都不可能满足。

只数 Voice 这一项（不含 header、参数 buffer、patch）使它是**严格下界**：
不可能拒绝一个分配器本来能接受的 rack；而按尺寸查询结果分配的 buffer 一定通过，
因为那个尺寸本身就含每 voice 120 字节加 header。

**故意不按 `system->max_voices` 限制** —— 那是 guest 提供的且未夹紧（`init_system` 第 1030 行），
而「语义上允不允许」在这里没有证据。这个检查是算术的、可证的。

双向验证（`_gv.cpp`，`CL_EXIT=0`）：对 1–64 voice × 0–4 patch × 1–4 output × 3 种参数尺寸、
共 3,840 个「恰好等于尺寸查询结果」的 buffer，**误拒 0 次、预算不足 0 次**；对
`size/120 + 1..3` 的计数、5 种 buffer，**漏检 0 次、内存池接受 0 次**。

### 2. 测试的结构常量全是错的（自己发现，比复审更严重）

`tests/boundary_math_test.c` 里写的是 `Voice=152 / Rack=128 / Patch=56`。用
`compile_commands.json` 里 `ngs.cpp` 的 RelWithDebInfo 那条命令（`[2]`）编译探针实测：

```
sizeof(Rack) = 112   sizeof(Voice) = 120   alignof(Voice) = 8   sizeof(Patch) = 36
```

`152/128/56` **既不是 Debug 也不是 RelWithDebInfo 的值**（Debug 是 136/128）。而
`docs/CHANGELOG.md` 的早期测量早已记录正确的 `112/120` —— 测试从来没引用它。

后果：所有「真实预算」断言（`336/280/880/4320/6720/4352`）都是从错误常量推出来的，
**它们与 helper 自洽，但与生产返回的值不同**。已按实测重算为 `272/232/640/2896/4528/3184`。

顺带修正 `docs/current-task.md` 的 `Voice 248 → 152` / `32-voice rack 32,880 → 23,280`：
两处都是旧布局，`32,880` 连按 248 都算不出来，来源不可考。改成可复算的
`112 + 32 × 120 = 3,952`。

### 3. 复审的反例在真实尺寸下不成立（自己发现）

R26 复审的头号结论是「恰好一个值会出错：`920,350,135`」。它是用 `Patch=56/Voice=152` 算的。
换成实测尺寸后（`_sw.cpp` / `_wp.cpp`，均 `CL_EXIT=0`）：

- `per_voice(INT32_MAX, 4) = 309,237,645,288`（不是 481,036,337,080）；
- 64 位回绕点是 **59,652,323** 个 voice（不是旧估计的约 3,830 万）；
- `920,350,135 × per_voice = 2.8461e20`，**未回绕 64 位**，截断后的余数
  `7,905,747,482,249,639,640` 远超 `UINT32_MAX`，**旧代码会正确拒绝它**。

**它不是反例。** 重新做全扫描（`_fa.cpp`，不设提前退出）得到真正的最小反例：

```
n = 59,653,067   patches_per_output = 2,147,456,884
per_voice = 309,233,791,416  (~309.2 GB)
n × per_voice = 1.8447e19   → 余数 4,293,121,256 ≤ 4,294,967,287
旧代码因此返回「装得下」，真实需求超出 4 亿倍。
```

该反例已写入测试，并顺带证明新形式会拒绝它。

### 4. 除法阈值断言是空的（复审第 3 条，确认）

原来写 `const int32_t fits = (int32_t)(limit / per_voice);`，而 `per_voice` 是那个 309 GB 量级的值
（旧常量为 481,036,337,080），于是 **`fits == 0`**。生产拒绝 `voice_count <= 0`，
所以这条断言从来没有测过一个合法的正数；而且它写成 `== UINT32_MAX || <= UINT32_MAX - 8`，
**连「被拒绝」也算通过**。

已重写：`per_voice = 120`（无 patch 的最小真实成本），
真实最大可容纳计数 `(limit - header) / 120 = 35,791,393`，
断言它**被接受且返回精确值 4,294,967,272**，而 `35,791,394` 被拒绝。
另加一条证明裸除法 `limit/per_voice = 35,791,394` 恰好高估一个 —— 这正是不能直接用它的原因。

`per_voice_cost(0,0,0)` 的注释也改了：它返回 Voice header（120），**永远不是 0**。

### 5. 测试没有 runner（自己发现）

`boundary_math_test.c` 的 76 条断言**没有任何 `run-*.bat` 引用它** —— 它此前只由一个临时脚本驱动，
而该脚本已被清理。所以「全套 328 项」从来不含这 76 条。

已补 `tests/run-boundary-math-test.bat`（只依赖 C 编译器，无外部依赖）。
现在 **18 个套件、336 PASS / 0 FAIL**，其中 boundary 84 条，其余 252 条来自另外 14 个套件
（三个 probe 只打印测量值、不做断言，不计入）。

### 6. 文档旧口径（复审第 1 条）

| 位置 | 原值 | 现值 |
|---|---|---|
| README runtime badge | `R21 verified` | 改为不带轮次的 `in-game verified (see matrix)`，避免每轮再漂 |
| README 工作流程段 | 本地 A8/C29 | A8/C30 |
| README 快速开始 | C 28 个提交 | C 31 个提交 |
| README PR C 统计 | `+3306 / -228` | `+3364 / -228` |
| README patch 校验表 | 223,573 B + 旧 SHA-256 | 227,852 B + `5FE8FA5A…` |
| README build-logs 描述 | 只提 R24/R25 | 加 R26 摘要链接 |
| README 目录树 | 38 个分提交、218.3 KB | 39 个（A8+C31）、222.5 KB |
| `tests/README.md` | boundary 60 条 | 84 条；总数 328 → 336、15 → 18 套件 |
| `R26_build_summary.txt` | 缺日志指纹 | 补两份原始日志的 SHA-256 与字节数 |

`R26_build_summary.txt` 里那句「920,350,135 是反例」也一并更正，并注明 R26 的两个二进制
**不受影响** —— 这是文档与测试基线的错误，不是已发布算术的缺陷。

### 验证

- `ninja -f build-Release.ninja <ngs.cpp.obj>` → `NINJA_EXIT=0`，零告警；
- `clang-format --dry-run --Werror vita3k/ngs/src/ngs.cpp` → 通过；
- `boundary_math_test.c`：84 PASS / 0 FAIL（原 76 条，含改写与新增）；
- 全套 18 个套件：336 PASS / 0 FAIL。

### 遗留

- 两组干净全量构建：**已完成**。C 单独 `4581`、A+C 联合 `4593`，均 `BUILD_EXIT=0`、
  `[511/512]`、零新增警告（见 `docs/build-logs/R27_build_summary.txt`）。
- 实机验证：**R27 第一轮两个包已通过（用户判定「通过」）**；
  注释 amend 后重建的 R27b（`81A657FC` / `D7DAD057`）同样已实机通过。
- `vita3k/ngs/src/ngs.cpp:1028` 的 `sys->racks().resize(parameters->max_racks)` 是**同一类**
  的无界 resize，本轮故意不扩大范围，留作单独议题。
- 上游 PR 未动（按流程，预审通过后才碰）。

---

## R26 —— `voice_count` 的无界循环与 64 位累加回绕（2026-12-10）

R25 复审（`Vita3K_Audio_Fixes_R25_PR_Combined_Review.md`）认可了 R25 的 64 位对齐修复，
但在同一条 `Rack::get_required_memspace_size` 路径上又提了一条 **Major**。它是对的，而且
比复审描述的更严重：我扫出了确切的反例。

### 问题

尺寸查询拿 `voice_count`（guest 提供的 `int32_t`）走了两遍循环 —— 一遍加 `sizeof(Voice)`，
一遍加每 voice 的 patch 项 —— 而「装不装得下 `uint32_t`」的判断放在两遍循环**之后**。
导出层的校验只拒绝 `<= 0`（`SceNgsUser/SceNgs.cpp:505`），没有上限。

1. **无界循环**：`voice_count = INT32_MAX` 时，一次尺寸查询要跑 `2 × 2,147,483,647` 次迭代
   才能得出「装不下」这个一次除法就能给出的结论。
   2. **累加器先回绕**：`patches_per_output` 取 `INT32_MAX` 时，每 voice 项是 **309 GB**，约 **59,652,323** 个 voice 就把
   `uint64_t` 撑破（R27 按实测 `Patch=36` 更正；当时写作 481 GB 与 38,347,922）—— 这个数远在 `int32_t` 范围内，
   所以循环后的阈值比较读到的是回绕后的小值，会**判定为「装得下」**。

### 实测反例

> **R27 更正：本节的反例数字是错的。** 它用 `Rack=128 / Voice=152 / Patch=56` 计算，而这三个
> 都不是任何构建配置下的真实尺寸（RelWithDebInfo 实测 `112 / 120 / 36`）。换用真实尺寸后
> `920,350,135 × per_voice = 2.8461e20`，**未回绕 64 位**，截断余数远超 `UINT32_MAX`，
> 旧代码会正确拒绝它 —— 它不是反例。真正的最小反例是 `n = 59,653,067` 配
> `patches_per_output = 2,147,456,884`（余数 `4,293,121,256`），详见 R27 第 3 节。
> 下面的原始记录保留，以便对照；**回绕这个缺陷本身是真实存在的**，只是这个具体取值不成立。

用闭式公式（`total = 128 + voice_count × per_voice`，无需迭代）遍历全部 21.47 亿个正
`int32`，当时得出「恰好有 1 个取值」会误报小值（该结论已按上框更正）：

| `voice_count` | 实际需要 | 旧代码返回 | 倍数 |
|---:|---:|---:|---:|
| 920,350,135 | 4.4e20 B | **2,454,267,144 B（2.29 GB）** | 少报约 2.9e11 倍 |

这正是前两轮一直在消灭的「少报」，从第三条路径漏了进来。

### 修复

先算单 voice 成本，再**先检查后相乘**，乘积不可能回绕：

```cpp
per_voice = align(Voice,4) + sum(align(param,4)) + patch_bytes;
if (per_voice != 0 && voice_count > (UINT32_MAX - 8) / per_voice) return UINT32_MAX;
total += per_voice * voice_count;
```

`per_voice` 对每个 voice 都相同（`init_rack` 给每个 slot 分配相同的模块和 patch 数），
所以用一次乘法替代两遍循环是**等价变换**，不是近似。对 8 种真实规模实测逐字节相同：
`272 / 232 / 640 / 2896 / 4528 / 3184`（模型不含参数缓冲；R27 按实测尺寸重算，当时写作 336 / 280 / 880 / 4320 / 6720 / 4352）。

### 验证

- `boundary_math_test.c` 新增 `test_voice_count_bound()`，**16 条断言**：309 GB 单 voice 成本、
  59.65M 回绕点、`59,653,067` 反例（R27 更正；当时是 481 GB / 38.3M / 920,350,135）、除法边界（最大可容与超出 1）、参数上限的常数时间拒绝、
  6 组真实规模、零成本不除零。该文件 **60 → 76**。
- 全套 **18 个套件重跑：336 PASS / 0 FAIL**（328 → 336，+8；新增 `run-boundary-math-test.bat`，此前 `boundary_math_test.c` 没有 runner）。

### 文档修正（复审第 5 节四条，全部确认存在）

1. README 目录树与「联合应用补丁」原写 **36 个：A8 + C28**；R25 时 C 为 29 个，故当时应为
   **37 个：A8 + C29**。R26 新增 C30 后为 **38 个：A8 + C30**，已按当前实际值更新。
2. README「实机证据」表只列到 R24 → 补 R25 两条（`A1EA5211` / `3EEC1126`）
3. `current-task.md` 把 PR C 状态写成 R24/28 提交 → 改为表格，分列**上游 head（C26 `d524d5c2`）
   与本地候选**，不再混为一谈
4. 版本计数式 `4589 = 4579 + 8 + 1 merge + 1 C29` **是错的** —— `4579` 已含 C29，不该再加。
   实测 `pr-ac-r24` 有 **2** 个 merge（R26 后为 3）。R26 修正后为：`4591 = 4580 + 8（A）+ 3（merge）`

### 构建与实机

| 配置 | head | 版本 | SHA-256 | 构建 | 实机 |
|---|---|---|---:|---|---|
| C 单独 | `e3995235` | 4580 | `B112385A` | 干净全量，`BUILD_EXIT=0`，199,902 行，0 错误 | ✅ **通过**（用户判定） |
| A+C 联合 | `7ae58f6f` | 4591 | `F35B1074` | 干净全量，`BUILD_EXIT=0`，199,900 行，0 错误 | ✅ **通过**（用户判定） |

两组实机均通过。但要说清楚它证明了什么、没证明什么：**实机通过说明正常路径没有被这次改写
破坏**（真实规模的 rack 预算逐字节不变，272/232/640/2896/4528/3184 都在 `boundary_math_test.c`
里钉着），**也不说明 R26 当时举的那个反例被游戏验证过** —— 那个取值后来被证定不成立（见 R27），真正的反例是 59,653,067；没有任何真实游戏会请求上亿个
voice。这个反例的证据只有模拟，靠的是闭式公式遍历全部 21.47 亿个正 `int32`。

### 遗留

- 上游 master 已从 `f58ed333` 前进到 `03f2ee95`（IO 修复，**未触碰**我们改动的任何文件）。
  是否 rebase 到新基线会影响版本计数，因此**本轮不动**，留待预审通过后一并处理。

---

## R25 —— 饱和之后又被对齐回绕（2026-12-10）

**触发：** 桌面上的 `Vita3K_Audio_Fixes_R24_PR_Combined_Review.md` 复审。R24 之后它只提了一条，但这一条
是我自己两轮前修别的东西时引进来的，而且**它把 R24 的修复整个抵消掉**。

### 唯一的阻塞项：饱和值窄化后被 32 位 `align3` 抹成 0

R24 把 patch 项的乘法改成 64 位精确值再饱和，看起来是对的。但紧接着那行把它窄化回 32 位，再交给
32 位的 `align3`：

```cpp
const uint64_t patch_bytes_saturated = patch_bytes_exact > UINT32_MAX ? UINT32_MAX : patch_bytes_exact;
const uint32_t patch_bytes = static_cast<uint32_t>(patch_bytes_saturated);
...
total += align3(patch_bytes, 4);
```

```cpp
uint32_t align3(const uint32_t value, const uint32_t alignment) {
    return (value + alignment - 1) & ~(alignment - 1);
}
```

`align3(UINT32_MAX, 4)` 在 32 位里算 `UINT32_MAX + 3`，等于 **2**（模 2³²），再 `& ~3` 得 **0**。
于是 patch 项对预算的贡献变成零，而 `init_rack` 照样按每个 slot 一个 `Patch` 分配 ——
**正是饱和本来要防的那种「预算报小、初始化越界」，被紧接着的对齐步骤又放了回来。**

实测算术（32 位无符号）：

| `align3(x, 4)` | 结果 |
|---|---|
| `0xFFFFFFFF` | **0** |
| `0xFFFFFFFE` | **0** |
| `0xFFFFFFFD` | **0** |
| `0xFFFFFFFC` | `0xFFFFFFFC`（本身已对齐，不回绕） |

可达性也确认了，不是理论问题。本目标上 `sizeof(ngs::Patch)` 实测 **56** 字节，所以

```
INT32_MAX × 4 路输出 × 56 = 481,036,336,928
```

必然饱和；而 `sceNgsRackGetRequiredMemorySize` 的参数校验只拒绝**负数** `patches_per_output`，
没有正数上界。旧链路对这个请求报 **232 字节**（112 Rack 头 + 120 Voice，patch 项对齐成 0；R27 按实测尺寸更正，当时写作 280 / 128 / 152），
游戏随后按这个尺寸排布下一块，`init_rack` 就越界。

**修复：** 彻底去掉窄化。新增 `align3_wide()` 在 64 位里对齐，对齐结果直接进 64 位累加器，
让它走到函数末尾已有的「不可表示就拒绝」判定，而不是消失。

```cpp
const uint64_t patch_bytes = align3_wide(patch_bytes_exact, 4);
```

| 输入 | 旧预算 | 新预算 |
|---|---|---|
| `INT32_MAX × 4` | 280（patch 项 = 0） | 4294967295（诚实拒绝） |
| 1 × 1 | 336 | 336（不变） |
| 4 × 4 | 1176 | 1176（不变） |

真实游戏用个位数 patch 数，两种写法结果**完全相同**，这就是为什么在游戏里从未出现。

### 测试

新增 `test_patch_bytes_alignment()`，17 个断言。复审准确地指出原测试只覆盖了 32 位乘法回绕和
64 位精确乘积，**没有覆盖「饱和结果喂给 align3」这个组合**。现在钉住：回绕本身（`UINT32_MAX`、
`-1`、`-2` 三档）、309 GB 精确值（R27 更正）、旧的 280 字节、新的拒绝、饱和边界两侧、以及真实输入不变。

`boundary_math_test.c` 从 43 个断言增至 **60** 个，全仓库断言总数 295 → **312**。

**我自己写错了一条断言：** 第一轮跑出 1 个 FAIL —— 我把 280 字节的**总预算**和 `patch_size`（56）
相比，断言它「小于一个 patch」。280 > 56，是假的。我真正要主张的是「总预算等于头部加 Voice、
patch 项贡献为零」，改过来后 60 PASS / 0 FAIL。

### 文档一致性（复审点名的四处，全部确认存在）

1. README 仍写「目前实机验证到的最新版本是 R21」，与 R24 两组实机通过矛盾 → 改为 R24。
2. 目录树仍写 33 个分提交补丁（A7 + C26）→ 改为 **36**（A8 + C28）。
3. 断言数与 `tests/README.md` 不一致：`decoder_lock_drain_test` 写 20，实际 24 → 已对齐。
4. `docs/build-logs/` 说明只提 R17/R19/R21 → 补上 R24+R25，并新增
   `docs/build-logs/R24_R25_build_summary.txt`。

### 验证

两次都是干净全量重建（先删 `.obj`/`.pdb`/`.lib`），不是增量：

| 配置 | 版本 | SHA-256 | 构建 | 实机 |
|---|---|---|---|---|
| C 单独 | `4579-32706a5f` | `A1EA5211` | `BUILD_EXIT=0`，199,902 行，0 错误 | ✅ 通过 |
| A+C 联合 | `4589-db09594d` | `3EEC1126` | `BUILD_EXIT=0`，199,900 行，0 错误 | ✅ 通过 |

- 补丁：29 个分提交补丁顺序应用 **29/29 成功**；squash 补丁 `git apply --check` 通过
- 测试：15 个套件全部重跑，**312 PASS / 0 FAIL**

**这次实机通过的意义：** 它覆盖的是 R25 修好之后的二进制，也就是 `align3_wide` 那条路径。
复审指出的缺陷（patch 项对齐成 0）只在超过 ~7,670 万 patch 数时才触发，真实游戏走不到那个
分支 —— 所以实机通过**不能**被读成「这个 bug 被游戏验证修好了」，它只说明这次改动没有破坏
原有的正常路径（`336`/`1176` 两档预算逐字节不变，这一点由 `boundary_math_test.c` 的
60 个断言钉住）。缺陷本身的证据是算术复算，不是实机。

### 遗留

- 无阻塞项。等待下一轮复审意见。
- 按流程，下列动作**要等预审通过之后**才做，现在不算待办：补齐 PR 描述、把 head 同步到上游、
  触发上游 CI。上游停在 A7/C26 是流程阶段性状态，不是遗漏。

---

## R24 —— 第三轮联合复审查出的两个漏网问题（2026-12-10）

**触发：** 桌面上的 `Vita3K_Audio_Fixes_R23_PR_Combined_Review.md` 复审。它总体认可 R23，但指出两处
「修了一半」。两条我都独立复算确认成立，不是误报。

### 一、`patch_bytes` 的乘法在进入宽累加器之前就已经回绕

R23 把 rack 尺寸的**累加**改成了 `uint64_t` + 饱和，但被加进去的那一项仍是 32 位乘法：

```cpp
const uint32_t patch_bytes = description->patches_per_output
    * output_count * static_cast<uint32_t>(sizeof(ngs::Patch));
```

`patches_per_output` 是 `int32_t`（guest 提供），`output_count` 是 `uint32_t`。两者相乘在 32 位无符号
上做模 2³² 运算，结果早在进入 `total` 之前就错了。**饱和一个已经回绕的项仍然是错的** —— 这正是它被漏掉的原因。

实测两条触发路径：

| 输入 | 精确值 | 32 位实得 |
|---|---:|---:|
| `65536 × 65536 × 36 B` | 154,618,822,656 | **0** |
| `-1 × 1 × 36 B` | −36 | **4,294,967,260** |

第一行最恶劣：结果是 0，等于「这个 rack 不含任何 patch」，而它恰恰是请求最多 patch 的那种。
负值那一行是 `int32_t` 符号扩展成约 42.9 亿。

**改为 `int64_t` 计算后饱和到 `UINT32_MAX`。** 真实游戏用的是个位数 patch 数（`4×2`、`8×2`），
乘积离 2³² 很远，所以实机上从未暴露 —— 这也是它躲过前两轮的原因。

### 二、reverb 还有两个字段没做有限性守卫

R23 给 `fReverb` / `fDryMB` 加了 `std::isfinite` 判断，但往下六行的 `fDecayTime` / `fDiffusion` 没加。
`std::clamp` 等价于 `max(min(v, hi), lo)`，与 NaN 的任何比较都为 false，**NaN 原样穿过**。

这两个比那两个 dB 电平更严重：

- `desired_decay` 会进 `pow(10, -3 / (decay * 10))`，NaN 会让 `feedback` 变 NaN，而 NaN 反馈会被存进
  comb 并沿着整条尾音乘下去。静音可以接受，**NaN 尾音是先爆一声再消失**。
- 紧随其后的重调条件是 `state->decay != desired_decay`。`NaN != NaN` 恒为 true，于是**每个 block 都
  重调一次，重新分配所有延迟线**。

**两处都改为先判有限性、再 `clamp`，回退值取各自区间下界**（0.1 s、0.0）。

### 测试（第一批）

`tests/boundary_math_test.c` 加了 13 个断言钉住这两处（乘法回绕 ×7、reverb 守卫 ×6），
其中包含「NaN 会让 feedback 变 NaN」这一因果链的实测，以及「NaN ≠ NaN 导致每帧重调」的直接断言。
总数 242 → **255**。

### 测试（第二批：A8 的四个缺口）

复审点名的 A8 测试缺口是真的：那四个修复都在 `SceAudiodecUser.cpp` / `codec/src/aac.cpp` 的
生产路径上，而 `decoder_lock_drain_test.cpp` 只对锁与排空决策建模，覆盖不到。新增
`tests/codec_partly_decode_test.cpp`（**40 个断言**）：

| 用例组 | 钉住什么 |
|---|---|
| codec 拒绝 | `STUBBED` 是立即调用 lambda，`return` 只离开 lambda；模型并排跑旧/新两种形状，并实测「AAC 有 backlog 时写入 = size_query + backlog，超出只按 size_query 分配的 span」 |
| broken resampler | 全 backlog 时报 false；**同时钉住 `frame_feedable` 在 `resampler_broken` 之前返回**，守卫只收窄 backlog 那一半 |
| size query | 仍上报帧长，但不再计进展；容量拒绝的复制也不算进展 |
| DecodeNFrames | 旧形状在第一格填满时 `break`（写 1 格、ES 消耗 0）；新形状 `continue` 填满后续格 |
| capacity span | `CapacityRestore` 保存/恢复，每轮限制 = 刚分配的 span，不再是 `UINT32_MAX` |

**总计 295 PASS / 0 FAIL。** 其中一次 FAIL 是我自己的预期写错：`has_drainable_output()` 里
`frame_feedable` 的早返回在 `resampler_broken` 之前，所以「feedable + broken」仍然报 true —— 代码是
对的，是我的模型把顺序写反了。已改为按真实分支顺序建模，并把这条顺序本身加成了断言。

### 构建与交付

两份产物，都是先删 `.obj`/`.pdb`/`.lib` 的干净全量重建：

| 配置 | 分支 / head | 版本 | SHA-256 | 日志 | 结果 |
|---|---|---|---|---:|---|
| C 单独 | `pr-c-ngs` / `b412afb1` | `4578` | `B06B6DBE` | 199,902 行 | `BUILD_EXIT=0`，`[511/512]` |
| A+C 联合 | `pr-ac-r24` / `32e76225` | `4587` | `F7CAE969` | 199,900 行 | `BUILD_EXIT=0`，`[511/512]` |

联合分支由 A 的 8 个提交合入 C 的 28 个提交，**文件零重叠**（A 在 `codec/` + `SceAudiodec/`，C 在
`ngs/`），合并无冲突。版本计数 `4578 → 4587` 正好是 8 + 28 + 1 个合并提交。

**实机结果（两个配置都通过）：**
- C 单独 `B06B6DBE` —— **用户判定「通过」**。
- A+C 联合 `F7CAE969` —— **用户判定「通过」**。这是 R22–R24 的全部改动第一次同时进入二进制，
  把 A+C 证据从 R21（`78349ACD`）推进到当前状态。

这一轮因此第一次同时拿到：**第三轮 `patch_bytes` / reverb 修复、A8 的四个 codec 修复、
以及两者合并后的二进制**，都在实机上验证过。此前 R23 只有 C 单独的实机结果，
A+C 停在 R21。

桌面交付目录 `Vita3K_R24_C_B06B6DBE` 与 `Vita3K_R24_AC_F7CAE969`，两者 SHA 均与构建树一致，无 Low 完整性标签。

### 复审中未采纳 / 未完成的部分

复审还提了四条，性质不同，记下判断依据：

| 建议 | 处理 |
|---|---|
| A8 补四类回归测试（codec 类型拒绝、scratch 容量、size query progress、跨 slot 继续） | ✅ 已完成，见上文「第二批」40 个断言 |
| C27 补生产路径验证（并发、重复入队、重复 release 等） | 部分已有覆盖（`rack_release_wait_test`、`scheduler_release_test`、`patch_lifecycle_test`），其余待评估 |
| 跑 R23 A 单独和 A+C 干净全量构建 | ✅ A+C 已完成（`F7CAE969`）。A 单独未重跑：A 在 R24 没有新增提交（仍是 `854a38a6`），R21 已有 A 单独全量构建 `FA1C6CF9` |
| 修 README 数字 + 加 `R23_build_summary.txt` | 数字已更新；summary 文件待补 |

**A8 的测试缺口是真的。** 那四个修复都在 `SceAudiodecUser.cpp` / `codec/src/*.cpp` 的生产路径上，
现有 `decoder_lock_drain_test.cpp` 是锁与排空决策的独立模型，确实替代不了。

---

## R23 —— 第二轮审阅的九条 finding（2026-12-10）

**触发：** #4576 收到第二轮 CodeRabbit 复审，九条 finding（3 Major + 6 Minor）。用户要求与 #4577 的四条一并处理，
并指出「总有一些共性」。

### 共性

两轮 finding 的形状高度一致，可以归成四类：

| 类别 | A 侧表现 | C 侧表现 |
|---|---|---|
| **成功但什么也没做** | `PartlyDecode` 返回 OK 而输出为空 | 第二次 `RackRelease` 返回 OK 而回调永不触发；暂停语音 key-off 后重新发声 |
| **状态没按契约更新** | 容量查询顺手 `progress_count++` | patch 退役时清掉两端记录，导致后续 volume 设置一律失败 |
| **缺少边界/容量校验** | `fits = frame + pending + 0x100` 溢出 | rack 尺寸 32 位累加回绕 |
| **生命周期竞态** | resampler 失败后仍报有可排空输出 | rack 注册与 teardown 无锁并发；队列重复插入 |

### 逐项修复

| 编号 | 修复 |
|---|---|
| **Major1** | `sceNgsRackRelease` 对已排队释放的 rack 改报 `SCE_NGS_ERROR_INVALID_HANDLE`，不再回 `SCE_NGS_OK` —— 调度器只从首个条目的回调释放一次，回 OK 等于告诉调用方「已受理」，而它等不到通知 |
| **Major2** | `deque_insert` 拒绝重复入队。`VoiceInit` 复位语音但不收回队列条目，随后的 `Play` 再插一次，`release_rack` 只删第一条就销毁语音，下一次 `update` 走进残留条目 |
| **Major3** | `init_rack` 全程持 `scheduler.mutex`，并把注册改为写入 `host->racks`。此前 `push_back()` 无锁，与 `release_system()` 竞争 |
| **Minor1** | 退役时保留两端记录，新增 `PatchAccess::Require::SourceOnly`：只读 patch 自身存储的 volume setter 用 SourceOnly，读目标端路由的仍要求 `BothEnds` |
| **Minor2** | 暂停语音**照常跑完整条链、只跳过投递**。跳过整链不可行 —— 包络模块在 `products[0].data` 为空时直接返回，release 永远不前进 |
| **Minor3** | reverb 的 wet/dry 用显式 `isfinite` 判断后再 `clamp`。`std::clamp` 会让 NaN 原样通过（它等价于 `max(min(v,hi),lo)`，与 NaN 比较全为 false） |
| **Minor4** | rack 尺寸改用 64 位累加，超过 `UINT32_MAX - 8` 饱和为 `UINT32_MAX`，给最后的 `align3` 留出可表示空间 |
| **Minor5** | 包络 release 改为**计数样本**而非在 float32 上递减。1.0 附近的 ulp 约 5.96e-8，长释放的单步低于它就会停滞 |
| **Minor6** | `BANDPASS_ZERO` 分子由 `(0,1,0)` 改为 `(alpha*q, 0, -alpha*q)` |

### 数值验证（新增 `tests/boundary_math_test.c`，30 个断言）

九条里有四条是纯数值/边界条件，原有测试（只覆盖状态迁移）碰不到，因此新增一个数值测试把公式钉住。

| 项 | 实测 |
|---|---|
| rack 尺寸回绕 | `30000 × 200000` 精确值 6,004,560,008；旧式 32 位回绕为 **1,709,592,712**；新式饱和 `UINT32_MAX` |
| `align3` 自身回绕 | `align3(0xFFFFFFFD, 8) = 0` —— 这正是需要饱和守卫的原因 |
| bandpass 旧式 | DC 增益 **58.4444**，中心 1 kHz 增益 **315.2509**，DC 占中心 **18.54%** |
| bandpass 新式 | DC 增益 **0.000000**，中心增益 **0.707100**（= Q） |
| `BANDPASS_PEAK` | 中心增益 **1.0000**，ZERO/PEAK 比恒为 Q |
| reverb `std::clamp` | NaN 原样通过（实测） |
| 包络 100 ms | float32 在样本 **4801** 归零（漂移一个样本），计数法在 **4800** 精确归零 |
| 包络 1e6 ms | float32 单步 2.08e-8 < ulp 5.96e-8 → **第 6 个样本起停滞**；计数法 48,000,000 样本后正常归零 |

**一处需要更正的旧说法：** 我此前口头报告过「旧 bandpass 的 DC 增益 58.44 比中心 41.50 更响」。**这是错的** ——
41.50 不是旧式的中心增益。实测旧式中心增益是 **315.25**，DC 58.44 只占其 18.5%。旧式的真正问题是
**DC 绝对泄漏**（一个带通在直流有 58 倍增益），而不是「DC 比中心响」。这个数字没有被写进过 README 或
CHANGELOG，只在测试里以正确形式固定下来。

### 构建与实机

```
Vita3K v0.2.1 4577-bc3dcce4-erobug/pr-c-ngs     SHA-256 C3A8B602
ninja -f build-Release.ninja   [511/512]        130,450 行日志   0 错误   BUILD_EXIT=0
```

干净全量重建（先删 `vita3k/**`、`tools/**` 下全部 `.obj`/`.pdb`/`.lib`）。**这轮特意不用增量** ——
R21 之后的一次增量里，我把 `ninja -n` 的预演输出误读成「无待办」（它实际报 `[1/2] Re-running CMake...`），
且曾在未加载 vcvars 的环境下跑过一次并以 `fatal error C1083: "cstdint"` 失败；这类失败不留可辨识痕迹。

实机：用户 2026-12-10 09:36 收到包后判定「通过」。

### 遗留

- R23 的两个 head 尚未推送上游（用户要求先推预审）
- #4577 / #4576 的 PR 描述仍停在 R21
- 三个 CI 检查仍 `not started`（需维护者批准）

---

## 补充：MP3 真实码流测试（2026-12-09）

**触发：** PR A 侧唯一遗留的缺口 —— R4 复审要求「不能只用 MPEG-1 样本证明」，此前只有容量算式的边界验证。

### 遇到的限制

`avcodec_find_encoder(AV_CODEC_ID_MP3)` 返回 null。查看 `avcodec_configuration()`：

```
--disable-everything --enable-decoder=aac ... --enable-decoder=mp3 ...
--enable-encoder=pcm_s16le --enable-encoder=ffv1 --enable-encoder=mpeg4 --enable-encoder=mjpeg
--disable-libmp3lame
```

**vita3k 的 FFmpeg 是裁剪构建，只有 MP3 解码器，没有任何 MP3 编码器。**

### 解决方式

手工构造合法的 Layer III 比特流：每帧 4 字节帧头（携带版本、采样率、码率，这三者决定帧长）+ 零填充的 main_data。

帧头给出的是真实的版本与采样率，**因此解码器报告的 `nb_samples` 和输出格式都是真的**，只是音频内容是静音。

### 结果

| 版本 | 规范帧长 | 解码器实测 | 预算放行 |
|---|---:|---:|---:|
| MPEG-1 @ 44100 Hz | 1152 | **1152** | 16/16 |
| MPEG-2 @ 22050 Hz | 576 | **576** | 16/16 |
| MPEG-2.5 @ 11025 Hz | 576 | **576** | 16/16 |

**并在真实帧上复现了 R3 的缺陷：** 把 MPEG-1 的 1152 界限套到 MPEG-2 流上，会拒绝掉每一个**本来完全正常**的帧。

### 明确记录的边界

1. **音频是静音** —— 帧头、帧长、采样率、输出格式为真，频谱不为真。够用于尺寸与格式问题，不够用于判断音质。
2. **不经过 `Mp3DecoderState`** —— 按 `receive()` 的方式调用 FFmpeg，但不能证明导出路径使用了这些界限。
3. **`ClearContext` 仍未在游戏内触发验证。**

---

### R9 门禁静态审计（复审第 8 节第 4 项）

重新清点全部导出，确认 R7 的 28 个门禁仍在、无新 API 绕过 `PatchAccess`。

- **28 个导出门控，28 个门控点，每个导出恰好一个**
- `NgsVoiceAccess` 19 + `PatchAccess` 5 + `Rack::acquire_owner` 2 + `host_state()` 2 = **28**
- 统计口径：按 `EXPORT(...)` 函数边界，每函数计一次；不按「是否直接解引用 guest 字段」过滤
- **Patch 家族 5 个入口全部经过 `PatchAccess`**
- `PatchCreateRouting` 用 `NgsVoiceAccess` 是**正确**的 —— 它处理新 routing 请求，此时 patch 尚不存在
- **9 个直接触碰 scheduler 的入口全部在门控内**
- **没有未门控的导出**：`VoiceDefGetTemplate1` 不需要门控（8 行、无 guest 参数、只返回静态定义）；早期脚本把它标成未门控是因为把紧随其后的辅助函数算进了它的范围

**审计局限：** 文本匹配而非控制流分析。能确认门控对象出现，不能证明它出现在每个 guest 访问之前 —— 后者靠人工逐入口核对。两轮审计结论一致。

---

## 第十四轮：R21 —— R20 复审的三条遗留 + 文档口径清理（2026-12-10）

**触发：** `Vita3K_Audio_Fixes_R20_Combined_Review.md`（152 行）。结论「目前仍不建议把 R20 当作可直接合并的最终版本」，
列出 1 条阻塞（A-1）、2 条 P2（C-6、C-7），外加文档与 PR 同步问题。

**处理原则：** 三条代码问题先回源码核对，再决定改法。**三条全部成立，无一误报。**

### 代码

| 编号 | 问题 | 处置 |
|---|---|---|
| **A-1**（阻塞）| `sceAudiodecPartlyDecode()` 是三个访问 decoder 的入口里唯一不取 `codec_mutex` 的，却又直接改写 `output_capacity` | 补锁，范围到函数结束；`output_capacity` 改为 RAII 恢复而不是留在 `UINT32_MAX` |
| **C-7**（P2）| `can_handle_release()` 不检查 `state`/`logical`，`process()` 检查，两端不对称 | **反了过来：`process()` 的两个检查是死代码** —— `get_state<T>()`/`get_logical_state<T>()` 惰性分配，只在分配抛异常时才为空。删掉死检查，改成断言 + 写明理由 |
| **C-6**（P2）| `0.95` 上限改动的不是精确退化点，而是整个 `diffusion < 1/12` 区间 | **先按复审建议试了 `nextafter`，实测证明它无效**，见下 |

### C-6 的实测过程（这轮最该记的部分）

复审说「若目标仅是避免精确的 1.0，考虑用 `nextafter(1.0f, 0.0f)`」。这是合理建议，我照做了，测试也确实
「通过」了 —— `filter_store` 不再是 0 而是 5.96e-8。但把它放进真实的 2 秒尾音测量后：

| 阻尼系数 | 低通转折频率 | 2 秒尾音能量 E[2k-24k] |
|---|---:|---:|
| `1.0` 精确值 | 0.0 Hz | 0（状态被钉死）|
| `nextafter(1.0f)` | **0.0 Hz** | **5.2e-11** |
| 再 100 ulp | **0.0 Hz** | — |
| `0.9999` | 0.8 Hz | 8.7e-5 |
| `0.99` | 76.8 Hz | 6.5e-3 |
| `0.95` | **391.9 Hz** | **3.3e-2** |

`nextafter` 只把「状态恒为 0」变成「状态恒为 5.96e-8」，一极点低通在 0 Hz 等于只通过直流，尾音能量比
`0.95` 低 **9 个数量级**。这不是修复，是换一种方式的失效。所以 **`0.95` 保留**，并把这个参数变化如实
记录下来：上限确实作用于 `diffusion < 1/12`（约参数范围的 8%），`module_pass_test` 现在断言这个区间的
大小（40 个采样点里 3 个被改），免得日后有人把它当成「只动了端点」。

两个测量程序固化进 `tests/`：`probe_pole_corner.c`、`probe_tail_energy.c`。

**这是第七次同类失误的变体** —— 前六次是「加了机制没验证边界」，这次是「照抄建议没验证建议本身是否有效」。
教训一致：**复审给的替代方案也要实测，不能因为它是复审提出的就当作已验证。**

### 测试

断言数 **204 → 212**：
- `decoder_lock_drain_test.cpp` 20 → 24：新增三入口共锁的互斥证明（旧逻辑下实测 `overlaps=86`，确实会失败，不是空转测试）+ `output_capacity` 恢复
- `module_pass_test.c` 16 → 20：新增「0.95 究竟改动了多少 diffusion」的量化断言

### 文档

复审第四节 §5 指出的 README/current-task 陈旧问题，核对后**部分成立、部分不成立**：

| 复审说法 | 核对结果 |
|---|---|
| README 仍写 A5/C21 文件数、「20 个提交」 | ❌ 不成立，上一轮已改。复审读的是旧快照 |
| 目录树重复列 `envelope_release_test.cpp`、漏 4 个新测试 | ✅ **成立**，已按真实目录重建（16 源 16 树，零遗漏）|
| 512 targets 与 442 steps 未解释 | ✅ **成立**。但我第一次写的解释是错的 —— 我编了「442 是编译动作数」，实际两者都是 ninja 目标数。真因是目标图不同 |
| 验证状态表把三种组合都写成 BUILD=0 | ✅ **成立**，已拆成「构建证据 / 实机证据 / 功能验证」三类 |
| 基线仍是 `7babe8b2` | ⚠️ **文档文字成立，但「待同步」这个结论错了** —— 见下 |
| #4576 仍是 R17 head、#4577 仍是 A5 | ✅ 成立，如实记录 |

### R21 上真机：A+C 联合两个目标游戏均正常

2026-12-10 08:32–08:39，用户以 A+C 联合构建（`78349ACD`）实测：

| 游戏 | 区间 | 时长 |
|---|---|---|
| `PCSG01124` 金色のコルダ２ff フォルテッシモ | 08:32:33 – 08:33:32 | 59 秒 |
| `PCSG00992` 遙かなる時空の中で３ Ultimate | 08:33:32 – 08:38:59 | 5 分 27 秒 |

无崩溃。3,662 行日志中 `[E]` 仅 1 条，是 `discordrpc::init` 失败（err_code 4），与音频无关。
10 行音频相关日志（`libngs` HLE、`sceNgsVoiceInit` stub、`set_default_preset`）无一条报错。

**一条比「没崩溃」更强的证据：** 日志第 564 行出现 `[ngs::PlayerModule::set_default_preset]:
Player reset state`，这是本分支 `2071c626` 引入的代码。它出现在真实运行日志里，说明打了补丁的
路径**确实被执行**，而不是碰巧没走到。此前几轮的实机结论只能证明「不崩溃 + 听起来对」，
这一条至少证明代码在跑。

**边界：** 仅覆盖 A+C 联合。C 单独（`AEFEE434`，语音半速）是 R19 的结果，仍成立且属预期 ——
那只证明 PR A 缺失时的行为。A 单独跑不了目标游戏。R20 的 C 单独（`9014606C`）仍未跑过。

### 第十五轮 R21 联合复审：文档统计过期，已逐项重算

`Vita3K_Audio_Fixes_R21_Combined_Review.md`（08:25）的结论是：**静态复审没有确认新的 P1 代码阻塞，
代码可以发起下一轮上游审阅**；但指出预审仓库的统计数字过期、R21 构建凭据缺失。这两项都是实的。

**它给的数字我全部独立复测了一遍，全部对上：**

| 项目 | 复审说 | 我实测 | 结论 |
|---|---|---|---|
| A 补丁文件数 | 6 | 6（`git diff --stat` 也是 `6 files changed`）| ✅ |
| A 增删行 | +841 / −49 | +841 / −49 | ✅ |
| C 补丁文件数 | 23 | 23 | ✅ |
| C 增删行 | +3,122 / −224 | +3,122 / −224 | ✅ |
| A 补丁大小 | 58,841 B | 58,841 B | ✅ |
| C 补丁大小 | 209,569 B | 209,569 B | ✅ |
| 逐提交补丁数 | 33（A7 + C26）| 7 + 26 | ✅ |

README 里对应的四处旧数据（`5 files / +669 / −42`、`21 files / +2634 / −209`、`55.4 KB`、
`203.0 KB`、`31 个：A 6 + C 25`）已全部按实测值重写。两个 SHA-256 也重算了，因为**旧摘要值对应的
是旧文件内容**，改成新大小却留旧摘要等于留下一个自相矛盾的校验表。改完已核对 README 里的 SHA-256
与文件实际值逐位相同。

**顺带一个此前没验过的说法现在验了：** README 说 A 与 C「文件零交集」。实测 `comm -12` 两个补丁的
文件清单，交集确为 0 —— A 的 6 个文件在 `codec/` 与 `SceAudiodec/`，C 的 23 个文件全在 `ngs/`。
这条此前是推断，现在是测量结果。

**补上了 R21 构建凭据：** 新增 `docs/build-logs/R21_build_summary.txt`。三份原始日志合计约 79 MB，
不适合入库，所以摘要里记了每份日志的 SHA-256 指纹，并写清每个数字可以用什么命令复算
（`git rev-parse <head>^{tree}`、`git rev-list <head> --count`、`strings` 取版本串、`sha256sum` 取 exe）。
复审建议的「外部归档地址」没有做 —— 该摘要的意义是「不依赖我的机器也能复核」，加一个我自己服务器上
的链接反而把复核前提换成了那个链接还在。

**写这份摘要时我自己犯了一次「凭记忆填数字」：** 三份 exe 的字节数我写成了 33,283,072 / 33,348,608 /
33,348,608。实测联合构建那份是 **33,357,824**，差了 9,216 字节。A 和 C 的 exe 已被后续构建覆盖、
无法回溯，所以那两行改成如实写「未记录」。能确认的只有 SHA-256 前缀和版本串（当时从 exe 里读的）。

### PR #4577 在 01:49 新增的复审：四条全部已被后续提交修掉

CodeRabbit 在北京时间 2026-12-10 01:49 对 #4577 追加了一次复审（我此前没注意）。它审的范围是
**`85f919be`**，也就是推送过的那个头；而我本地此后又加了两个提交：

```
85f919be  ← 复审审到这里
6dc5c896  codec: serialize per-decoder operations and report failed clears
30056a51  codec: serialise the partial-decode entry point too
```

逐条回源码核对的结果 —— **四条 finding 在 `30056a51` 上全部已修复，无一遗漏**：

| # | 复审意见 | 在 `85f919be` 是否成立 | 在 `30056a51` 的状态 |
|---|---|---|---|
| 1a | 第 407 行只锁了赋值不够，整个 receive 要串行 | ✅ 成立 | ✅ 已修，锁在第 149 行覆盖 `decode_audio_frames` 全程（269–512），第 384 行的赋值在其中 |
| 1b | 第 365 行 `pcm_size_max` 小于一个包时会无限积压 | ✅ 成立 | ✅ 已修，第 414 行「Empty the backlog before consuming another packet」 |
| 2 | 第 284 行构造 `CapacityGuard` 前要判空句柄 | ✅ 成立 | ✅ 已修，第 279 行 `if (!decoder) return RET_ERROR(...)` |
| 3 | 第 146–151 行 AAC reset 失败仍返回成功 | ✅ 成立 | ✅ 已修，第 156 行 `if (!decoder->flush()) return RET_ERROR(SCE_AUDIODEC_ERROR_API_FAIL)` |

**所以这四条不需要再改代码，需要的是把分支推上去让复审看到。** 这正是「推送待指令」这个状态的实际
代价：复审每跑一次都要重算一遍已经修好的东西，而 PR 页面上的内容越旧，越容易让人以为问题还在。

这与本轮开头那次误判是同一类问题的两面 —— 那次我把**旧文档**当成**新事实**（以为基线没对齐）；这次是
把**旧提交**当成**当前代码**（差点又去改一遍已修好的地方）。判断依据只能是「复审审的是哪个 commit」。

### 一处我自己搞错的「待办」：基线其实早已对齐

复审说「基线仍是 `7babe8b2`，当前 `f58ed333`，待同步」。我照着立项，准备重放补丁去「对齐」。
用户提醒：「昨天对齐以后没有新 commit 啊，不该没对齐」。回头查 reflog：

```
pr-a-aac@{2026-12-09 15:17:22}: rebase (finish): onto f58ed333
pr-c-ngs@{2026-12-09 15:17:33}: rebase (finish): onto f58ed333
```

**两个分支在昨天就已经 rebase 到同一个上游基点 `f58ed333`，不存在待同步的改动。** 复审读到的是
README 里的一行过时文字（「基线 `7babe8b2`」），那是**文档没更新**，不是**分支没对齐**，我把这两件事
当成了一件。

实测复核（不是看 reflog 下的结论）：在 `f58ed333` 上开干净 worktree 重放补丁 ——

| | 重放得到的 tree | 分支 tree | 是否一致 |
|---|---|---|---|
| A（7 补丁）| `e3a7c091` | `e3a7c091` | ✅ |
| C（26 补丁）| `6739529a` | `6739529a` | ✅ |
| A+C（33 补丁，A 先）| `12fb3c33` | — | — |
| A+C（33 补丁，C 先）| `12fb3c33` | — | ✅ 与上同 |

所以真正要修的是**文档里的基线文字和可复现指令**（README 第 34-41 行按旧基线建分支，照做会建错基点），
分支本身一个 commit 都不用动。

**教训与前七次同类：** 这次不是「加了机制没验边界」，而是「把文档陈述当成了代码事实，直接立项去改代码」。
复审描述的是文档状态，我下意识当成仓库状态。**凡是要动手改 git 历史之前，先查 reflog 和实际 tree。**

另外自查发现一处**我自己的数字没有凭据**：README 记 R19 的 C 单独构建 199,892 行，但 R19 归档已不存在，
现存唯一 R19 日志是 181,628 行。已更正，并把无留存日志的行标为「未留存」，不再当作已验证数字。

---

## 第十三轮：R20 —— 合并复审 12 条代码问题 + 6 条文档问题（2026-12-10）

**触发：** `Vita3K_Audio_Fixes_R19_CodeRabbit_Combined_Review.md`（233 行）。结论是「当前不建议把这套版本当成『已完成、可合并』的状态」，其中 3 条为阻塞项。

**处理原则：** 18 条全部先独立回源码核对，再动代码。**核对结果 18 条全部成立，无一误报** —— 这次没有出现前几轮那种「复审说的问题在代码里不存在」的情况。

### 阻塞项（P1）

| 编号 | 问题 | 修复 |
|---|---|---|
| **C-1** | `sceNgsRackRelease` 的裸 `condvar.wait(lock)` | 改为谓词等待「调度器空闲 或 正在关闭」 |
| **C-2** | `init_rack` 在 guest 给的地址上无条件 placement-new | 构造前校验 `alignof(Rack)`，不满足则记日志返回失败 |
| **A-1** | 解码器 `std::mutex` 与 ClearContext 自锁；`flush()` 结果被丢弃 | 改 `std::recursive_mutex`；`flush()` 返回 `bool` 并向上传播 |

**C-1 为什么是阻塞项：** `VoiceScheduler::update` 在跑 guest 回调时会**同时放开** `voice_lock` 和 `scheduler_lock`，并且是**先清 `is_updating` 再 notify**。所以从清标志到等待者重新拿到锁之间，第二个 update 完全可能先拿到锁开始跑。那一轮持有 rack 的 voice，并且在自己的回调处再次放锁 —— 等待者正好从这个窗口进来。原来的事后检查只看 `closing` 和 generation stamp，两者此时都正常（rack 还活着、系统没在关闭），于是检查通过，`release_rack()` 把 rack 在 B 脚下销毁。

新谓词为 `!is_updating || closing`，与 `sceNgsSystemRelease` 用的是同一个条件。等待返回后不再放锁，因此走到释放就证明调度器空闲，且在 rack 消失前不可能开始新一轮。

### 其余代码项（P2）

| 编号 | 问题 | 修复 |
|---|---|---|
| **C-3** | 用 `Ptr<Voice>` 绕一圈再 `get(mem)` 取 key，与裸指针不同源 | 统一以 `Voice*` 为 key，`Ptr` 形式转发 |
| **C-4** | biquad 历史跨播放残留 | 新增 `on_state_change`，仅在「进入 ACTIVE」时清零 |
| **C-5** | wet=0 时提前 return，干声也被吞掉、延时线冻结 | 改为把 wet 路径衰减到 0，不 return |
| **C-6** | diffusion=0 → damp 恰为 1.0，单极点被永久钉死 | `Comb::init` 夹到 < 1 |
| **§6** | 只问 `owns_release()`，不问「这一轮能不能跑」 | 增加 `can_handle_release()`，两者都满足才算拥有释放 |
| **A-2** | 解码器句柄为空时未报错 | 补 `SCE_AUDIODEC_ERROR_NOT_HANDLE_IN_USE` |
| **A-3** | 只在下发后排空，积压时可能超调用方缓冲 | 下发前先排空，且仅在有积压时 |
| **A-4** | 同 A-1 | 随 A-1 一并 |

**C-3 的具体危害：** `Ptr::get(mem)` 会看 `mem.use_page_table`，但 `Ptr(T *, const MemState &)` 构造函数是直接拿 `pointer - &mem.memory[0]` 算偏移，**根本不看这个标志**。对 page-table / native-buffer 映射，这个偏移描述的是页表永远不会交出的地址。于是「同一个 voice」的两种写法会得到两个不同的 key。

**C-5/C-6 的取舍：** `damping = clamp01(1 - diffusion * 0.6)` 这个映射**故意不在原处加夹取**，而是把上限放进 `init()`。这样 R19 已验收的音色在所有正常取值下完全不变，只修掉 diffusion=0 那个本来就坏掉的端点。

**§6 是这一系列第六次同类失误** —— 加机制时没验证边界行为。所以这次的条件是**从 `process()` 自己的提前 return 逐条抄下来的**（bypassed、输入 product 缺失、参数不可用、granularity ≤ 0），不是凭印象列的。

### 文档项（§9，6 条）

| 问题 | 修复 |
|---|---|
| README 快速开始路径缺 `a-codec/`、`c-ngs/` 子目录 | 改为 `git am ../patches/commits/{a-codec,c-ngs}/*.patch` |
| C 计数写 15，实际 19（现 25） | 更新，并删掉逐行 `git am` 的残留续行 |
| 补丁大小与 SHA-256 过期 | 换成实测值 |
| 提交总数写 20，实际 24（现 30） | 更新 |
| `tests/README.md` 写「Eight test sources」「other six runners」 | 改为 14 / 12，并补 4 个新测试的行 |
| 构建矩阵把 A 单独的旧证据与 R19 的两次构建混在一起 | 分开标注 |

### 测试

新增 4 个测试程序，全部**先证明能抓住旧缺陷，再证明修复后通过**：

| 测试 | 断言 | 旧逻辑下失败数 |
|---|---:|---:|
| `module_pass_test.c` | 16 | 10 |
| `rack_addressing_test.cpp` | 11 | 2（对齐部分为新增，无旧代码可比） |
| `rack_release_wait_test.cpp` | 12 | 1（旧逻辑释放「released while busy」） |
| `decoder_lock_drain_test.cpp` | 20 | 模型为新增，锁递归性用 `std::mutex` 会真死锁 |
| `scheduler_release_test.c`（扩展） | 24（+8） | 6 |

**全部测试实测：14 个源文件、204 项断言、0 失败。**

### 自测中修正的 4 处自身错误

记下来是因为它们都属于「模型写错而不是代码写错」，正是这套测试最容易骗过自己的地方：

1. `rack_addressing_test` 的 `Ptr` 往返模型一开始写成恒等式，掩盖了真正的分歧点。
2. `module_pass_test` 的 A 段把 `previous` 传反了，于是「清零」断言恒假。
3. 同文件 C 段想用 wet_silent 时的输出去观测混响回环 —— 而那条路径的输出按设计就是纯干声，改看延时线本身。
4. `decoder_lock_drain_test` 第 5 例的期望值算错：容量守卫的语义是「还剩不到一帧就停」，不是「把缓冲填满」。

### 构建

`pr-c-ngs` 干净完整重建 **442 步、`BUILD_EXIT=0`、零错误**；12 个改动文件 clang-format 全部合规。

### 遗留

- PR A 的 `6dc5c896` 尚未做干净完整重建（上一次因跨分支残留对象失败，与代码无关）。
- 运行时验证（R20 需重新跑 10 分钟长测）。
- 文档中的补丁大小/SHA 需在补丁重新生成后再次核对。

---

## 第十二轮：R18、R19 —— CodeRabbit 对 PR #4576 的十三条复审（2026-12-10）

**触发：** PR #4576 第二轮自动复审新增 13 条意见。

**用户指令：「全修」** —— 不区分严重程度，不argue哪些是误报。

**十三条全部成立，其中至少四条是本系列自己引入的回归。**

### 最严重的一条：release 修复实际上是空的（#13）

第十一轮交付的 release ramp，在实机上**只跑了约 5 ms 就结束**，而配置的 release 是 100 ms。

原因在 `VoiceScheduler::update()` 的回退分支：

```cpp
// 修复前
if (FINALIZING && is_releasing && !finished) {
    is_releasing = false;
    finished = true;      // → stop()
}
```

**这个条件无法区分「ramp 进行中」和「ramp 已完成」。** envelope 在 ramp 中途返回 `false` 并保持 `is_releasing = true`，一个**完全没有 envelope 的链**看起来一模一样。

48 kHz、256 帧一块 → 每块 5.33 ms。100 ms 的 release 有约 19 块，**第 1 块之后就被判定为「没完成」而 stop() 了**。

#### 修复：让「谁负责 release」变成显式声明

新增 `Module::owns_release()`，默认 `false`，`EnvelopeModule` 覆写为 `true`。回退分支只在**链里没人认领**时才跑：

```cpp
if (FINALIZING && is_releasing && !finished && !release_owned) { ... }
```

其中 `release_owned` 只统计 `owns_release() && !is_bypassed` —— **被 bypass 的 envelope 不算认领**，否则一个被旁路的 rampler 会让 voice 永远停不下来。

### 我上一轮的测试为什么没抓到

**测试只测了 envelope 模块本身，从没测过它与 scheduler 的交互。**

`envelope_release_test.cpp` 直接调用 `process()` 并循环推进时间，ramp 自然跑满 100 ms —— 全程通过。而真实路径是 scheduler 决定要不要继续调用 `process()`，**那一层完全没被覆盖**。

新增 `tests/scheduler_release_test.c` **16 项**，第 1 节直接量化缺陷：

```
[PASS] blocks survived before completing: 5 of 5
```

**修复前这个值是 1。**

### 我在修复过程中又改错了一次（#12）

CR 原文是「用**进入时状态**决定是否跑链」，我读成了「取消这个判断」，把循环写成无条件：

```cpp
for (size_t i = 0; /* 没有条件 */; i++)
```

**新写的测试用例 6 立刻失败** —— 已 FINALIZING 的 voice 也会跑一遍模块链。改为：

```cpp
for (size_t i = 0; !entered_finalizing && i < voice->rack->modules.size(); i++)
```

**这是本轮唯一一次「测试在我提交前抓住了错误」。**

### 其余十二条

| # | 问题 | 修复 |
|---|---|---|
| **1** | 同步等待后直接读 `rack->system`，而该 rack 可能已被延迟释放 | 等待前记录 generation，等待后复核，通过前不碰 rack 内任何字段 |
| **2** | 同一次 update 内重复释放同一 rack，第二个队列项拿到已销毁的指针 | 队列改 `std::deque` 可遍历；按 generation 去重；执行前再复核 |
| **3** | `condvar.wait(lock)` 裸等待，通知可能被另一个 update 消费 | 改用谓词 `!is_updating \|\| closing` |
| **4** | 非循环 envelope 停在零点后，Stop→Play 重播全程静音 | 进入 ACTIVE 时重置 `nCurrentPoint`、`fPosition`、`fCurrentHeight` |
| **5** | 全零时长循环每样本从不同点进入，增益在 0.25/0.75 间跳变 | 命中迭代上限时复位到 loop start |
| **6** | 目标 rack 释放时直接丢弃源侧槽位，分配泄漏 | 改为标记 `output_sub_index = -1` 保留槽位 |
| **7** | 报告尺寸未补齐到 8 字节（388 % 8 == 4），下一个 rack 头错位 | `return align3(total, 8)` |
| **8** | `init_system` 先建 host state 再分配 header，失败后残留活条目 | 先分配 header，失败时析构 `System` |
| **9** | `lock_params` 对空参数块返回 `&info`，调用方写穿 null | 拒绝小于 `SceNgsParamsDescriptor` 或 `data` 为空的块 |
| **10** | player 在 keyOff 时回到起点，release 从样本开头淡出 | `else if (is_keyed_off && !is_releasing)` |
| **11** | 嵌套 `sceNgsSystemUpdate` 被接受，会提前清 `is_updating` | `update()` 返回 `UpdateResult`，重入返回 Busy |
| **12** | 见上 | 链门控用进入时状态 |
| **13** | 见上 | `owns_release()` + 回退条件 |

### 关于 #10 的归属

`PlayerModule::on_state_change` 里那个 `is_keyed_off` 分支**是上游代码，不是我们引入的**。

它本身没错 —— 在「keyOff = 立即切断」的前提下，回到起点是合理的。**是我的 release 改造让这个前提失效了**：voice 现在会继续播放并淡出，而淡出的是「被倒回起点后的音频」。

所以修法不是删掉上游逻辑，而是给它加一个前提：**正在 ramp 时不要倒回**。无 envelope 的链（无人认领 release）仍然倒回，保持上游原有行为。

### 关于 #7 的自我批评

这是我上一轮「修复」得不完整。

第十一轮把 `get_required_memspace_size` 从「总数取整一次」改成「逐项 `align(size, 4)` 后求和」—— 这修好了 Voice 的**内部**对齐（实测 388 → 232）。**但没注意总和不一定是 8 的倍数。**

单品 rak 报 388，`388 % 8 == 4`。游戏把下一个 rack 紧挨着放，**那个 rack 的头就落在 4 字节对齐上** —— 在任何 per-Voice 断言能看到之前就已经错了。

**教训：修「内部布局」时必须同时检查「整体尺寸」，因为整体尺寸是别人（游戏）用来摆放下一个对象的依据。**

### 验证

| 构建 | SHA | 标题 | 结果 |
|---|---|---|---|
| C 单独（R19） | `AEFEE434` | `pr-c-ngs @ 4b192e9c` | ✅ **10 分钟实机，声音正常、语音半速、音效收尾自然** |
| A+C（R19） | `9D820F59` | `pr-ac-r19 @ 0290411b` | ✅ **用户确认通过** |

**「音效收尾自然」是本轮的关键观测量** —— release 从 5 ms 变成真正跑完 100 ms，收尾不该再有突兀切断感。

两个构建的窗口标题都由 CMake 从实际 git 状态生成，分支名与提交哈希可在界面直接核对。

### 本轮流程事故（记录，不掩饰）

构建 A+C 期间，我为了让补丁与分支同步，执行了 `git checkout pr-c-ngs` —— **而这个 checkout 发生在 `pr-ac-r19` 的编译尚未完成时**。

后果：同一棵 build tree 里的 `.obj` 混入了两个分支的代码，正是本系列此前反复踩过的「跨提交复用陈旧目标文件」。**产物已作废并全量重建**（清理 504 个 `.obj`/`.pdb`/`.lib` 后重跑），最终交付的 `9D820F59` 是干净构建。

**这条规则我已经写过两次，仍然违反了两次**（一次在构建中切分支，一次切换后未立即清理目标文件）。已把「不得在构建进行中切换分支」补进 `docs/build-logs/` 的操作约束。

### 新增测试 28 项

- `tests/scheduler_release_test.c` —— **16 项**，#12/#13，上轮的盲区
- `tests/envelope_segment_test.c` —— **12 项**，#4/#5/#10

（初次统计写成 32 项是错的：README 里的数字必须由实际运行结果得出，不能凭印象填。）

**写这两份测试时，我自己的测试装置错了 3 处**（段起点增益本来就是 0、首样本是瞬态、段目标振幅取值错误），全部在提交前修正并在注释里写明原因。

### 本轮自我批评

**这是第五次「加了机制却没验证边界行为」**：

| 轮次 | 机制 | 没验证的边界 |
|---|---|---|
| R8 | PatchAccess 重读注册表 | 4 个新洞 |
| R11 | 分配失败检查 | 总体静音 |
| R15 | release 接线 | 起点取错字段 + 静音泄漏 |
| R16 | on_state_change | 漏了 guest 侧状态 |
| **R18/R19** | **release 保持排队** | **scheduler 回退逻辑把进行中当成已完成** |

前四次的共同点是**只验证「我写的那个函数」**，这次也一样：envelope 的 ramp 测得很细，**但决定它有没有机会跑完的那一层没测**。

**规律很清楚：我不能只测自己改的那个函数，必须测「调用它的那一层」是否真的会调用它。**

---

## 第十一轮（2026-12-09）

**触发：** 对 CodeRabbit 九条修复的第二轮复审，指出 7 项残留 —— 其中两项是我修 CR 时**新写进去的行为缺陷**。

### 问题 1（P0）：`closing` 是锁外读取的数据竞争

**复审原话：**

> 让关闭状态的读写都由同一把 scheduler mutex 保护；不要只把 `bool` 改为 atomic 后就认为竞态已经解决。

**核实成立。** `closing` 是普通 `bool`：`sceNgsSystemRelease` 在锁内写，`sceNgsSystemUpdate` 在**锁外**读，且检查与使用跨了一次加锁。

**修法（比建议更彻底）：** 把 `closing` 移进 `VoiceScheduler`。这样**类型层面只有一个访问路径**，所有访问必然在 `mutex` 下。`update()` 加锁后检查，返回 `bool`，导出层用返回值判断。

**这把「先检查后加锁」变成了「同一次锁持有内检查并使用」。**

### 问题 2（P1）：release 完成后同 block 剩余样本重新发声

**核实成立。** ramp 归零时清掉 `nReleasing`，但同一 audio block 剩余样本会回落到普通插值分支，重新取到非零 `fCurrentHeight`。

**修法：** 新增 `release_silent`，release 完成后本 block 剩余样本强制为 0。

### 问题 3（P1）：release 起点用的是段起始高度

**核实成立。** `fCurrentHeight` 到段结束才更新，段内用的是 `interpolate(fCurrentHeight, target, t)`。KeyOff 落在 Attack 中点时会**把音量跳回段起点**。

**修法：** 新增 `release_start`，进入 release 时按当前位置算出真实增益。

**实测：** 1.0 秒 Attack 的中点 KeyOff → 段起始 0.000，实时增益 0.500，release 起点取 **0.500** ✅

### 问题 4（P1）：`init_rack` 失败时不注销 Rack

**核实成立。** `Rack::Rack` 构造时 `register_live(this)`，但失败路径只清理 Voice。Rack 从未进入 `system->racks()`，system teardown 也回收不到。

**修法：** `rollback` 提前到 header 分配之前，包含 `Rack::unregister_live` + `~Rack()`，且放在 Voice 之后（Rack 析构会释放 Voice 借用的 host 容器）。

### 问题 5（P2）：断言建议 —— 已采纳

每 Voice 断言 `addr % alignof(Voice) == 0`。

**理由（复审指出）：** 重排分配顺序的论证从 Rack 自身放置位置起步，而 mempool 只保证 4 字节。**Rack 基址若不是 8 对齐，重排就不足以保证 Voice 对齐。**

### 问题 6（P2）：release 无专项测试 —— 已补

`tests/envelope_release_test.cpp`，12 项，直接覆盖问题 2、3。

### 问题 7（P3）：构建摘要 hash 过期 —— 已更新

**并修掉一个自己发现的问题：** 增量构建日志只有 733 行，不能用来生成「全量构建」摘要。改为代码定稿后重新全量构建（199,934 行）。

### 本轮的关键约束

**`SceNgsEnvelopeStates` 是 guest 可见结构**（游戏通过 `sceNgsVoiceGetStateData` 读回），**不能加字段**。

`release_start` / `release_silent` 放进新增的 `EnvelopeLogicalState`（`ModuleLogicalState` 派生），与 `PlayerLogicalState` 同模式。**未改 guest 布局。**

### 验证

| 项 | 结果 |
|---|---|
| C 单独全量构建 | `BUILD = 0`，199,934 行，exe `2BB4D715` |
| A+C 全量构建 | `BUILD = 0`，199,934 行，exe `B2D0D49C` |
| 实机（C 单独）| ✅ 声音正常，语音半速 |
| 实机（A+C）| ✅ **语音、BGM、音效全部正常** |
| 新增测试 | 12 项全通过 |
| 格式检查 | clang-format 22.1.3 / 23.1.6 均 0 违规 |

### 自我批评（第五次同类）

**我修 CodeRabbit 的意见时，又写进了两个新缺陷（问题 2、3 都是 release 逻辑的错误）。**

模式与前四次一致：**加机制/加检查时，没有验证它在边界条件下的行为**。

- R8：加 `PatchAccess` → 留下 4 个新漏洞
- R11：加「分配失败要回滚」→ `alloc_raw(0)` 误判 → 完全无声
- R15：加 release 接线 → 起点取错字段、完成后不清静音

**这轮的收获是：问题 2、3 都是「只有写测试才能发现」的类型** —— 它们不会崩溃，只会让音质微妙地不对。**复审要求补测试是对的。**

---

## 第十一轮：R16、R17 —— 音效消失（2026-12-10）

**触发：** 用户实机长跑后报告「部分音效消失」。这不是静态审查或模型测试能发现的——它需要真实游戏、高频触发、足够长的时间。

### 根因：guest 侧 release 状态在重播时没有被清除

`nReleasing` 只由「release ramp 持续到零」这一条路径清除。中途 `stop()` 只清 host 侧的 `is_releasing`，清不到它。

完整泄漏链：

```
1. keyOff  → is_releasing = true，nReleasing 待设
2. release ramp 进行中（nReleasing = 1）
3. 游戏 Stop / Kill 该 voice
   → VoiceScheduler::stop() 清 is_releasing = false   ✅
   → nReleasing 仍是 1                                ❌ 残留
4. 下次 Play → ACTIVE
   → on_state_change 只清 release_silent / release_start
   → nReleasing 仍是 1
5. process() 见到 nReleasing = 1 → 走 release 分支
   → fReleaseScale 已接近 0 → 立即静音
   → 该 voice 永久失效
```

**症状正是「音效随时间逐渐变少」**：每个被中断过 release 的 voice 都永久失效。

### 修复

`on_state_change` 在 Voice 进入 ACTIVE 时，同时清 guest 侧两个字段：

```cpp
state->nReleasing = 0;
state->fReleaseScale = 1.0f;
```

**注意 `SceNgsEnvelopeStates` 是 guest 可见结构**（游戏通过 `sceNgsVoiceGetStateData` 读回），不能加字段。`release_start` / `release_silent` 放在新增的 `EnvelopeLogicalState` 里。

### 同轮另两项修复

**数组越界（高）：** `nCurrentPoint` 在钳制之前就被用作数组下标。游戏在播放中调短 `uNumPoints` 时，`nCurrentPoint` 保留旧值，随后 KeyOff 的 release 分支会越界读取。钳制已移到所有索引之前，并额外按新段长约束 `fPosition`。

**版本可验证性：** 此前所有构建都从同一分支产出，窗口标题一律显示 `pr-ac-r16`，无法从界面区分版本。现在每个交付版本用各自分支构建，标题可直接核对（`pr-ac-r17` / `pr-c-ngs` / `pr-a-aac`）。

### 本轮自我批评

**同一个地方错了两次。**

R16 加了 `on_state_change`，但只清 host 侧两个字段。复审当时的警告是准确的：

> 在一个明确且覆盖**所有重播路径**的生命周期节点清除 release 专用 host 状态

我把它读成「清 host 状态的时机」，而真正的问题是 **guest 侧也没人清**。

**教训：** 说「清理状态」时，必须逐个列出状态的每一份副本（guest 可见块 / host logical state / Voice 本体标志），逐一确认清理点。只说「清 release 状态」是不够的。

### 验证

| 构建 | SHA | 标题 | 结果 |
|---|---|---|---|
| C 单独 | `CF38D3F1` | `pr-c-ngs` | ✅ 声音正常，语音半速 |
| A+C | `1149E7FE` | `pr-ac-r17` | ✅ **15 分钟高频触发音效，全部正常** |
| A 单独 | `F4BFED97` | `pr-a-aac` | ✅ BUILD = 0 |

新增 `tests/envelope_replay_test.cpp` 9 项测试，其中第 1 节直接复现用户报告的症状（中途中断 release 后重播），第 3 节模拟 8 个 voice 依次中断重播。

---

## 第十轮：CodeRabbit 复审九条（2026-12-09）

上游 PR 建好后 CodeRabbit 自动审阅：#4576（NGS）8 条 Major，#4577（codec）1 条 Major。
**九条全部成立，没有误报。** 其中五条是本系列补丁自己引入的回归。

### 我引入的回归（四个）

**#4576-2 死锁。** 给 `sceNgsSystemUpdate` 加外层 scheduler 锁后，`VoiceScheduler::update`
内部又锁一次（recursive_mutex）。`update` 在跑 finished callback 时释放的是**它自己那次**
acquire，外层仍持有 —— 回调里若等另一 guest 线程调同一 system 的 voice API，就永久阻塞。

修法：导出层不再持锁，只保留 shared_ptr 保活；`closing` 检查交给 `update` 内部那次可释放的
acquire。

**#4576-4 patch 槽位泄漏。** R9 删掉全局扫描后，`release_rack` 删除 patch owner 记录时不再
清存活那一端的 `ports[out][sub]`。之后 `PatchRemoveRouting` 因查不到记录拒绝，`Voice::patch`
又看到槽位被占 —— 该槽位永久泄漏。

修法：`PatchOwner` 记录 `output_index`/`output_sub_index`，删记录前先清存活端槽位。

**#4576-8 Voice 错位。** 我删掉「第二份 VoiceLock 拷贝」（312→156 字节）省了内存，但
156 % 8 = 4，第二个 voice 落在 8 字节边界偏 4 的位置。

修法见下文「对齐」一节。

**#4576-6 volume 被清空。** R9 让「未路由 patch 也能写 volume」成为合法操作，但
`Voice::patch()` 无条件 `memset` matrix，于是「写了又被清」。

修法：只在新分配 patch 时清零。

### 遗漏的三条

**#4576-1** `release_system` 按地址重查 host state，而不是用调用者已验证的那个。
同地址重建后会把 teardown 指向新对象。修法：加形参传入。

**#4576-3** envelope 的 release 分支从不可达 —— `nReleasing` 全代码库只有读，**没有任何赋值点**。
`keyOff` 走 `FINALIZING`，scheduler 跳过所有模块直接 stop。

修法：新增 `Voice::is_releasing`；`off()` 置位，`update()` 在 release 期间继续跑模块链，
envelope ramp 到零后返回 true 并清标志。

**#4576-7** `init_rack` 失败不回滚已注册的 host state（`patch_table_for` 条目、live 登记）。
修法：失败路径回滚。

### 上游缺陷一条

**#4576-5** `MempoolObject::alloc_and_init()` 无条件 placement new，`alloc_raw` 返回空时
在空指针上构造。修法：调用点拆成 `alloc()` + 显式 placement new，**不改上游 `mempool.h`**。

### codec 回归一条

**#4577-1** `pcm_size_max` 是**单帧**大小，我当成了整次调用的总预算。上游原版是
`assert(pcm_size_given <= pcm_size_max)` 每帧断言后累加；我写成累计总量比较，导致
`sceAudiodecDecodeNFrames(ctrl, 4)` 解完第 1 帧就 break，返回 0 却只交付 1/4 音频。

修法：每帧用 `frame_start` 重新起算。

---

### 修复过程中又引入的一次回归

修完上述九条后，目标游戏**完全无声**，`sceNgsRackInit` 返回 `SCE_NGS_ERROR`。

原因是我为修 #4576-7 加的「分配失败要回滚」检查：

```cpp
if (!v->datas()[i].info.data) { rollback(); return false; }
```

而 `mixer.h` 和 `output.h` 的 `get_max_parameter_size()` **返回 0**，
`BUSS_SAS_EMULATION` 的 voice 链包含它们，于是 `alloc_raw(0)` 被调用。它不是无操作：

```cpp
aligned_size = align(0, 4) = 0
if (blocks[i].free && blocks[i].size >= 0)   // 恒真
    division.offset = blocks[i].offset + 0   // 游标不前进
    blocks[i].free  = false                  // 但块被标为已占用
```

返回 offset 0（空 Ptr），并吞掉唯一空闲块。**原来的代码不检查返回值，所以这个状态损坏被
忽略了；我加了检查，就把它读成"分配失败"，整条音轨没了。**

修法：零大小参数缓冲直接跳过，不碰池。

**定位靠的是临时加的诊断日志**（`requested=0 memspace_size=232 free_blocks=0`）。
这条日志保留在失败路径上 —— rack 初始化失败会让游戏完全失去音频，值得留证据。

### 内存布局的两个独立问题（必须分开看）

**预算不足**和**地址错位**是两件事，预算够不代表对齐，对齐也不代表空间够。

**预算：** `get_required_memspace_size` 原来把整块相加后取整一次，而 mempool 对**每次**
分配各自 `align(size, 4)`。合并取整丢掉了每次分配的余量，报告值小于实际消耗，多 rack 时
后一个块落进前一个里。

修法：按 `init_rack` 的真实分配序列**逐项 4 字节取整累加**。

**对齐：实测确认存在，且不需要改 mempool。**

```
sizeof(Rack)=112  sizeof(Voice)=120  alignof(Voice)=8
sizeof(Player)=84  sizeof(Envelope)=72  sum=156 (mod 8 = 4)

原顺序: Rack, [Voice, player, envelope]×2
  Voice #0 @112  aligned
  Voice #1 @388  MISALIGNED (388 % 8 = 4)

新顺序: Rack, Voice, Voice, [params]×2
  Voice #0 @112  aligned
  Voice #1 @232  aligned
  总字节数 664，完全不变
```

原理：C++ 保证 `sizeof(T)` 必是 `alignof(T)` 的倍数，`Rack` 和 `Voice` 的 `alignof` 都是 8，
所以连续分配的所有 Voice 偏移都是 8 的倍数。参数缓冲只需 4 字节对齐，落在哪都合法。

**没有给通用 `mempool` 增加 `align` 参数** —— 那会改变其他调用方的布局与释放逻辑。

### 本轮验证

| 项 | 结果 |
|---|---|
| PR C 全量构建 | `BUILD = 0`，199,934 行，0 错误 |
| A+C 全量构建 | `BUILD = 0`，199,934 行，0 错误 |
| 格式检查（clang-format 22.1.3 / 23.1.6）| 0 处违规，两版本一致 |
| PR C 单独运行 | ✅ 声音正常，语音半速（A 未应用时的基线）|
| A+C 运行 | ✅ 语音、BGM、音效全部正常 |

---

## 第九轮（2026-12-09）

**触发：** R8 复审确认「没有发现必须阻止提交的 P0/P1 级新问题」，剩两处 P2 一致性问题和文档收尾。

### R8-01 (P2) — 锁前快照在等待期间可能过期

**复审给出的交错：**

1. 线程 A 查到 patch 记录为 `(source=S, dest=D1)`，随后等 scheduler mutex
2. 线程 B 持锁把同一 patch 从 D1 改路由到 D2
3. D1 仍存活，A 拿到锁后 `still_live(S)` 和 `still_live(D1)` 都通过
4. 但 `PatchGetInfo` 读到的是 **D2 的 patch 内容 + D1 的通道信息**

**不会 UAF**（旧 D1 若已释放会被 generation 挡住），但会返回自相矛盾的快照。

**修复：** `PatchAccess` 拿到锁后**再查一次 registry 并比对** source/dest 两端指针与 generation，不一致则拒绝。`host_tables_mutex` 在 scheduler 锁内获取，符合 teardown 现有锁序（scheduler → host_tables）。

### R8-02 (P2) — `Voice::patch()` 取了 `dest_owner` 却未比较

**问题：** 「两端必须同 system」这个不变量当时**只由 `sceNgsPatchCreateRouting` 保证**，不在数据写入点。`PatchAccess` 只锁 source 的 scheduler，若未来有别的调用路径绕过那个检查，destination 的 teardown 就不受这把锁保护。

**修复：** 注册前显式要求 `dest_owner == source_owner`；不满足则不登记 PatchOwner。

**后果说明：** 不登记意味着后续所有 `PatchAccess` 都会拒绝该 patch —— 这是正确结果，因为这种 routing 的两端不共享一把锁。

### 测试修正（复审 4.1 三项）

| 问题 | 修正 |
|---|---|
| R8 版实际断言 **14 项**，README 写 15 | R9 补到 **26 项**（新增重路由与错误 handle 两节），并逐条核对。**统计口径统一为「实际 `checkCase()` 调用数，不计 helper 定义」** |
| `patch_acquire()` 忽略 patch 地址，任意记录都能命中 | `PatchRecord` 存 key，**精确匹配**；新增「错误 handle 不解析」测试 |
| 用整数计数「验证」C++ 析构顺序 | **删除该表述**，改为明说「真正的保证是成员声明顺序，只有静态阅读类能确认」 |

**新增第 6 节直接测复审场景：**

```
[PASS] stale snapshot would pass a liveness-only check   <- R8 的漏洞
[PASS] re-reading the registry detects the re-route
```

### 文档修正（复审 5 的 7 项）

| 项 | 修正 |
|---|---|
| 快速开始缺 0007-0010 | 补齐 C 系列全部 10 个 |
| 补丁数 12（A4+C8）| **14**（A4+C10）|
| PR C diffstat `+2204/-195` | **`+2287/-198`** |
| R8 测试计数（旧文档写 15）| **实际 14**（15 把 helper 定义行计入了）。R9 扩充夹具时曾到 19，当前 R9 夹具为 **26** |
| `tests/README.md` 缺 R8 测试 | 补完整说明 + 运行方式 |
| 目录树新旧条目重复 | 整理为实际 9 个文件各一次 |
| 顶部运行矩阵 R7 SHA | **R9** |

**并在 `tests/README.md` 明确写出这些测试不能证明什么：**

> 如果 `SceNgs.cpp` 停止调用 `still_live()`，所有测试仍会通过。这个连接必须靠阅读导出函数体和实机运行建立，不是这些文件能证明的。

---

## 第八轮（2026-12-09）

**触发：** R7 复审指出 28 个入口的覆盖声明不成立 —— Patch 路径仍有三处竞态。

### C-R7-01 (P0) — PatchGetInfo 在验证前读取 patch

**复审指出的顺序：** acquire → lock → 只查 `closing` → **读 `patch->source` / `patch->dest`** → 才 `still_live`。

`release_rack()` 不设整个 system 的 `closing`，所以等待者取到锁后 `closing` 仍是 false，先读了已释放的 patch，后面的检查保护的是**已经发生**的访问。

**修复：** 所有 Patch 入口改用统一的 `PatchAccess`，构造顺序是「查 registry → 加锁 → 查 closing → **复检 source** → **复检 dest** → alive」，**验证通过前不读 patch 任何字段**。

### C-R7-02 (P0) — 三个 PatchSetVolume 锁后不复检

**问题：** `recorded_source` 和 `source_generation` 取出后从未使用。取得锁后只查 `closing`，直接写 `patch->volume_matrix`。

**修复：** 同上，`PatchAccess::ok()` 已包含两端复检。

### C-R7-03 (P1) — owner 生命周期短于锁

**问题：** `shared_ptr<SystemHostState>` 在内层 `{}` 中，`unique_lock` 在外层。内层结束 `host` 析构，锁仍持有 `host->scheduler.mutex`。若内层 `host` 是最后一个引用，`SystemHostState` 会在锁仍持有时被销毁。

**修复：** `PatchAccess` 的 `host` 成员声明在 `held` 之前，析构顺序保证 owner 比锁活得久。

### C-R7-04 (P1) — PatchGetInfo 不验 destination

**问题：** registry 只记 source。destination 所在 rack 单独释放时，source liveness 能通过，随后 `dest->rack->channels_per_voice` 解引用已析构对象。

**修复：** `PatchOwner` 记录两端（source + dest，各带 generation）；`Voice::patch()` 在两者都确定有效时捕获。

### 复审第 5 点 — registry miss 的语义

复审要求「解释并落实合法但尚未 routing 的 Patch 生命周期保护；registry miss 不能同时代表未 routing 和已 teardown」。

**核实结论：** `Voice::remove_patch()` 只设 `output_sub_index = -1`，**不擦除 registry 记录**。

因此：

| 状态 | registry 记录 |
|---|---|
| 已路由，后来 unroute | **仍在**，能解析 |
| teardown 销毁 | **已擦除** |

**miss 的唯一含义是「已销毁」**，可以安全拒绝。三个 setter 不再把 miss 当作「未路由」放行。

### 本轮测试

`tests/patch_lifecycle_test.cpp` — 14 项，覆盖：

1. destination rack 单独释放（R8 拒绝 / R7 错误接受）
2. 正常存活 patch 通过
3. registry miss = 已销毁（unroute 保留记录）
4. owner 必须比锁活得久（R7 反例 vs R8）
5. source 单独释放也被拒

**其中 4 项是 R7 错误行为的对照**，用来证明漏洞真实存在，而不是只断言 R8 正确。

### 本轮自我批评

**同一个缺陷第三次出现：「检查没有覆盖到访问」。**

R5：加存活登记 → 然后用 `voice->rack->system` 找 owner（先检查后解引用）
R6：registry 直接记 owner → 但 `PatchGetInfo` 仍先读 patch 再验
R8：统一 guard → 这才是结构性正确

**教训：** 加一种保护机制后，必须**重新清点还有哪些路径没被覆盖**，而不是假设「加了机制 = 全覆盖」。R7 我数了 28 个入口，却没检查每个入口内部的**顺序**。

---

## 第七轮（2026-12-09）

**触发：** R6 复审。总体结论「PR C 进入 R7，不建议以 R6 版本提交上游」；PR A 维持原结论。

### C-1（P0）—— 13 个入口不等于全部入口

**复审的验收要求：**

> 对所有 `SceNgs.cpp` 导出函数做一次完整清点。凡是读取或写入 `Voice`、`Rack`、`Patch`，或调用
> `module_storage()` / `datas()` / `patch_table_for()` 的路径，都必须说明其生命周期保护来自哪里。
> 不能只审计当前 13 个入口。

**这条批评成立。** 我做了一次覆盖全部 **59 个导出**的清点，发现 **14 个**完全没有 gate：

| 类别 | 入口 |
|---|---|
| `module_storage()` 逃逸 | `sceNgsVoiceBypassModule`、`GetModuleBypass`、`GetStateData`、`LockParams`、`SetModuleCallback`、`UnlockParams` |
| guest 直读 | `sceNgsVoiceGetModuleType`、`sceNgsRackGetVoiceHandle`、`sceNgsPatchGetInfo` |
| guest 直写 | `sceNgsVoiceSetFinishedCallback` |
| Patch 写入 | `sceNgsVoicePatchSetVolume`、`PatchSetVolumes`、`PatchSetVolumesMatrix` |

**修复后 28 个入口纳入保护：**

| gate | 数量 |
|---|---|
| `NgsVoiceAccess` | 19 |
| `acquire_patch_owner` | 5 |
| `Rack::acquire_owner` | 2 |
| `host_state()`（system 级）| 2 |

**三个 Patch 音量入口用条件 gate：** 有 registry 记录则加锁校验；无记录（patch 尚未路由）则按原行为写入。注释里说明了为什么不能无条件拒绝 —— 游戏允许在路由前配置音量，拒绝会让音效混成静音（R1 时期的实际症状）。

### C-2（P1）—— `PatchRemoveRouting` 的全局扫描

**复审指出：**

> `ngs::State::systems` 是普通 vector，无全局锁。`release_system` 只持有自己的 scheduler mutex 就 erase。
> 持有 system A 的锁无法阻止 system B 修改这个 vector。

**成立。** 已改为直接使用 registry 记录的 source pointer：

```cpp
const ngs::Voice *recorded_source = nullptr;
if (!ngs::acquire_patch_owner(patch.get(emuenv.mem), recorded_source, source_generation, host))
    return RET_ERROR(SCE_NGS_ERROR_INVALID_ARG);

std::unique_lock<std::recursive_mutex> scheduler_lock(host->scheduler.mutex);
if (host->closing) return RET_ERROR(SCE_NGS_ERROR_INVALID_HANDLE);
if (!ngs::Voice::still_live(recorded_source, source_generation))
    return RET_ERROR(SCE_NGS_ERROR_INVALID_HANDLE);
```

`find_patch_source_voice()` 因此失去唯一调用者，已删除。

### C-3（P1）—— `PatchCreateRouting` 的 destination

**先确认 API 约束：** `SceNgsPatchSetupInfo` 没有 system 字段；`VoiceScheduler::patch()` 用 source 的 scheduler 执行 `get_position(dest)` 和 `resort_to_respect_dependencies(dest)`。

**已校验 destination 与 source 同属一个 system**，跨 system 明确拒绝并 `LOG_WARN_ONCE`。这样单锁保护是成立的，而不是假装覆盖两个 system。

### C-4（P2）—— `SystemHostState::generation` 是死代码

**复审指出：**

> 仅在 host-state 创建时递增一个字段无法区分两个相同地址的裸指针。

**成立。** 这个字段没有任何读取点：guest 持有的是 `sceNgsSystemInit` 返回的裸 `System*`，原样传回，无处携带 ticket。地址复用后两个指针是同一个数字，任何比较都区分不了。

**已删除**，并在 `scheduler.h` 写明理由；同时说明 voice/rack 的 stamp 为什么有效 —— 它们的句柄是宿主自己解析的，这是本质区别。

---

### 第七轮的自我批评：同一个缺陷犯了两次

R5 加了存活登记表，然后：

```cpp
if (!acquire_generation(voice, generation))   // 先验证
    return;
ngs::System *system = voice->rack->system;    // 立刻解引用 ← 窗口在这里
```

**先检查、后解引用 —— 检查保护的是已经发生的访问。** 窗口只是从「锁后」挪到了「锁前」。

R6 让 registry 直接记录 owner，才真正消除。R7 复审再次确认了这个方向，并把覆盖范围从 13 个扩展到 28 个。

**教训：** 完成一种保护机制后，必须重新清点「还有哪些路径没被这个机制覆盖」，而不是假设已经全覆盖。

---

### 第七轮验证结果

| 状态 | 日志行数 | 编译错误 | exe SHA | 结果 |
|---|---|---|---|---|
| PR A 单独 | 199,728 | **0** | `5BF0DCDF` | BUILD = 0 |
| PR C 单独 | 199,934 | **0** | `EF5C3251` | BUILD = 0 |
| A + C 联合 | 199,934 | **0** | `37126E1F` | BUILD = 0 |

**运行验证（用户实机）：**

| 版本 | 结果 |
|---|---|
| **PR C 单独（R7）** | ✅ 正常启动，语音半速（基线）|
| **PR A + C（R7）** | ✅ **一切正常** |

---

## 第六轮（2026-12-09）

**触发：** R5 复审指出 R5 自己的修复有原则性错误。

### C-1 (P0) — 验证了 guest 指针，然后解引用了它

**复审的核心批评：**

> 用一个 host-side registry 验证 guest pointer，又在获得保护锁之前解引用了那个 guest pointer。

**这个批评成立，而且是我自己的 bug。** R5 加了存活登记表，`NgsVoiceAccess` 这样写：

```cpp
// R5：先验证存活
if (!ngs::Voice::acquire_generation(voice, generation))
    return;

// 然后立刻解引用同一个指针去找 owner  ← 窗口在这里
ngs::System *system = (voice && voice->rack) ? voice->rack->system : nullptr;
```

**检查完再访问，等于没检查。** 并发窗口只是从「锁后」移到了「锁前」。

**修复：registry 直接记录 owner，不再去 guest 对象里找。**

| registry | 记录内容 |
|---|---|
| `VoiceLiveness` | `generation` + `shared_ptr<SystemHostState> owner` |
| `RackLiveness` | 同上（原来只存常量 `1`，连 generation 都没有） |
| `PatchOwner` | `source` + `source_generation` + `owner` |

**`NgsVoiceAccess` 现在完全不碰 guest：**

```cpp
// 只用 voice 地址查 registry，同时拿到 stamp 和 owner
if (!ngs::Voice::acquire_owner(voice, generation, host))
    return;

held = std::unique_lock<std::recursive_mutex>(host->scheduler.mutex);

// gate：到这里才允许碰 voice
if (host->closing || !ngs::Voice::still_live(voice, generation)) {
    alive = false;
    return;
}
```

### C-2 (P0) — 覆盖仍不完整

复审列出 5 个遗漏点，全部核实成立并修复：

| 入口 | R5 的问题 | R6 修复 |
|---|---|---|
| `sceNgsRackRelease` | `rack->system` 锁前读取；`live_racks` 无 generation | `Rack::acquire_owner` + generation |
| `sceNgsPatchRemoveRouting` | `patch->source` 锁前解引用 | `acquire_patch_owner`（registry 查） |
| `sceNgsPatchCreateRouting` | `source->rack` 锁前读取 | `access.system_state()->scheduler` |
| `sceNgsVoicePause` / `Resume` | `is_paused` 锁前读取 | 移到 gate 之后 |
| `sceNgsVoiceGetOutputPatch` | `rack->vdef` 锁前读取 | 移到 gate 之后 |

**另外统一了 3 处 `voice->rack->system->voice_scheduler()`：** KeyOff、Kill、Play 全部改走 `access.system_state()`，不再重读 guest 字段。

### C-3 (P1) — SystemHostState 缺 generation

复审要求所有 registry 都能发现地址复用。`live_voices` 和 `live_racks` 有，`system_states` 没有。

**已加：** `ensure_host_state()` 分配时写入 `next_system_generation++`。

### 审计结果

**剥离注释后，13 个受保护入口全部无锁前 guest 字段读取：**

```
sceNgsVoicePlay / KeyOff / Kill / Pause / Resume        无
sceNgsVoiceGetInfo / Init / SetParamsBlock / SetPreset  无
sceNgsVoiceGetOutputPatch                              无
sceNgsRackRelease                                      无
sceNgsPatchRemoveRouting / PatchCreateRouting          无
```

第一次审计有 4 处报警，核查后是正则匹配到注释里的 `rack->system` 文字，剥离注释后全部消失。

### 新增测试：`tests/lifecycle_order_test.cpp`（17 项）

复审说 R5 的测试「没覆盖本轮实际遗留的锁前解引用」。新测试做**顺序对照**：

```
=== 1. teardown 落在 lookup 与 lock 之间 ===
  [PASS] R6 refuses the call
  [PASS] R6 took no guest access before the gate
  [PASS] R5 would still refuse after the lock
  [PASS] ...but R5 already touched the freed object   ← 反向验证
```

**最后一项是关键：它证明 R5 的顺序确实会触碰已释放对象，而 R6 不会。**

### 文档修正（复审 D 节）

| 问题 | 修复 |
|---|---|
| `docs/current-task.md` 停在 R4，且「不得简化 V5 设计」约束未说明 | 构建表更新到 R6 |
| README 缺少运行时验证对应的 exe SHA | 补 `2369DF49` / `87CAD4FA` |
| 测试计数 14 vs 15 不一致 | 统一为「15 项 R5 + 17 项 R6」 |

### 第六轮验证结果

| 状态 | 日志行数 | 编译错误 | exe SHA | 运行 |
|---|---|---|---|---|
| PR A 单独 | 199,728 | **0** | `5BF0DCDF` | ❌ 上游已崩溃（测试依赖）|
| **PR C 单独** | 199,934 | **0** | `2369DF49` | ✅ **正常启动，半速** |
| **A + C 联合** | 199,934 | **0** | `87CAD4FA` | ✅ **一切正常** |

---

## 第五轮（2026-12-09）

**触发：** R4 复审指出「`shared_ptr` 只能保住 mutex，保不住 guest 对象」，并要求把「等待者在 teardown 完成后醒来」作为验收核心。

### C-1 (P0) — 等待者醒来后仍可能访问已析构对象

**复审的问题成立。**

R4 用 `shared_ptr<SystemHostState>` 保住了 scheduler 和 mutex 的生命周期，但：

- `Voice` / `Rack` 在 guest 内存里，由 `release_host_state()` 之后的对象析构销毁
- 等待者的流程是「取 `shared_ptr` → 阻塞在 scheduler mutex → 得到锁 → 解引用 `voice->rack->system`」
- **中间「得到锁」到「解引用」之间，teardown 可能已经把对象销毁**
- `shared_ptr` 只保证 mutex 还活着，**不保证 `voice` 指向的内存还是有效对象**

**修复：三项机制。**

**1. 存活登记 + 代际戳**

```cpp
// teardown 在析构前注销
Voice::unregister_live(voice);
// 访问者在同一把锁下复检
if (!Voice::still_live(voice, generation)) { alive = false; return; }
```

- 登记表 `live_voices` / `live_racks` 用 host 指针作 key
- 每个登记项带单调递增的**代际戳**
- `NgsVoiceAccess` 在构造时记下票号，取到锁后**在同一把锁下**复检

**代际戳还解决了一个复审没点明的问题：地址复用。** 如果释放和重建恰好落在同一地址，旧等待者的票号不匹配，同样被拒绝。只查「地址是否存在」会误放行。

**2. `closing` 门控**

```cpp
// sceNgsSystemRelease：在同一把锁内置位，然后销毁
std::unique_lock lock(host->scheduler.mutex);
host->closing = true;
release_system(...);          // 仍持锁
```

等待者醒来后检查 `host->closing`，为真则返回 `INVALID_HANDLE`，不接触对象。

**3. `host_state()` 改为 acquire-only**

```cpp
// 之前：operator[] 会为已释放的 system 复活一个空状态
// 现在：只查不建，查不到返回 nullptr
```

**这修掉了复审 C-1c 指出的问题：** 已释放的 system 不再被"复活"成看似有效的状态。

### C-2 (P0) — 覆盖 7 处 → 12 处

补齐复审列出的入口：

| 入口 | 保护 |
|---|---|
| `sceNgsSystemUpdate` | system 级 `closing` 检查 |
| `sceNgsVoicePlay` | `NgsVoiceAccess` |
| `sceNgsVoiceKeyOff` | `NgsVoiceAccess` |
| `sceNgsVoiceKill` | `NgsVoiceAccess` |
| `sceNgsVoicePause` | `NgsVoiceAccess` |

**C-1c 同时修复：** `sceNgsPatchRemoveRouting` 不再在加锁前解引用 `patch->source`。

### C-3 (P1) — 零 release 时长语义

**复审的问题成立：** R4 只避开了除零，实际行为是**冻结在当前音量**，这既不安全也不符合游戏期望。

**现在明确实现为立即静音：**

```cpp
if (params->uReleaseMsecs == 0) {
    state->fReleaseScale = 0.0f;   // 立即静音
    height = 0.0f;
}
```

**理由是游戏语义：** boss 倒地、场景切换这类快速切换需要立即淡出，而不是"永远停留在当前音量"。

**但这是对硬件行为的推断，标注为 approximate。** 分别测试了 `segment_len == 0` 与 `segment_len > 0` 两种情况的振幅行为，不只测"没有除零"。

### D-3 — 可复现材料

复审要求测试可复现，已提交到 `tests/`：

```
tests/
├── README.md              测试说明、边界声明、如何运行
├── lifecycle_test.cpp     NGS 生命周期竞态 15 项
├── ffmpeg_probe.c         FFmpeg MP3 输出格式探测
├── run-lifecycle-test.bat
└── run-ffmpeg-probe.bat
```

**README 里明确划了边界：**

> `lifecycle_test.cpp` 复制了 `ngs.cpp` 内部静态辅助的判断逻辑，能验证**判断逻辑本身**是否正确，**不能**验证真实代码调用了这套逻辑（那要靠构建 + 运行）。

**同时如实标注：MP3 MPEG 三版本的样本测试仍缺失。** R4 要求「不能只用 MPEG-1 样本证明」，我做的是**容量算式的逻辑边界测试**，不是**真实码流解码测试**。两者差别写进了未验证清单。

### 第五轮验证

| 状态 | 日志行数 | 编译错误 | exe SHA-256 前缀 |
|---|---|---|---|
| PR A 单独 | 199,728 | **0** | `5BF0DCDF` |
| PR C 单独 | 199,934 | **0** | `5ED8C167` |
| A + C 联合 | 199,934 | **0** | `2339E861` |

**运行验证（用户实机）：**

| 版本 | 结果 |
|---|---|
| PR C 单独 | ✅ 正常启动，语音半速（基线）|
| **PR A + C** | ✅ **语音与 BGM 全部正常** |

**专项测试：15 项全通过**

```
1. 等待者在 teardown 后必须拒绝     2 PASS   ← 复审核心场景
2. 无 teardown 时正常放行          1 PASS
3. 同地址重建被代际戳拒绝           3 PASS
4. host_state 只查不建             3 PASS
5. rack 单独释放被发现             2 PASS
6. 零 release 立即静音             3 PASS（含 segment_len 两种取值）
```

---

## 第四轮（2026-12-09）

**触发：** R3 复审提出五项任务（三项 P0 在 A，两项在 C）与一项 A4 要求。

### A2 (P0) — MP3 容量预检用了固定值

**复审指出：** 调用方按 MPEG 版本分配 PCM 容量（MPEG-1 = 2304 字节/声道，MPEG-2/2.5 = 1152），
而解码器用固定 1152 样本预检。MPEG-2 帧只有 576 样本，用 1152 的界会要求两倍缓冲区，
把合法帧误判为装不下。

**修复：** 构造时传入本流的真实帧样本数。

```cpp
case SCE_AUDIODEC_MP3_MPEG_VERSION_1:    make_shared<Mp3DecoderState>(ch, 1152);
case SCE_AUDIODEC_MP3_MPEG_VERSION_2:
case SCE_AUDIODEC_MP3_MPEG_VERSION_2_5:  make_shared<Mp3DecoderState>(ch, 576);
```

### A2 (P0) — MP3 输出格式是继承来的，不是请求来的

**复审指出：** 调用方按 `samples * channels * sizeof(int16_t)` 记账，但解码器用
`av_get_bytes_per_sample(context->sample_fmt)`。二者一致的前提是 FFmpeg 恰好选了 16-bit 格式，
而这只靠默认值。

**实测（不靠推测）：** 写了独立探测程序链到 bundled avcodec-61：

```
decoder: mp3
supported sample_fmts: s16p s16
after open: sample_fmt = s16p  (bytes/sample = 2, planar = 1)
```

**结论：当前是对的，但靠默认值。** 改为显式请求：

```cpp
context->request_sample_fmt = AV_SAMPLE_FMT_S16P;
// open 之后校验，不匹配则标记格式不可用，receive() 拒绝出音频
```

### A2 (P0) — 容量不足时消费了帧却送不出

**复审指出：** `decode_audio_frames()` 在 send 前只检查「剩余容量能否放下一个交错 PCM 样本帧」
（channels × 2 字节），这远小于一个解码帧。不能保留结果的解码器会被送包、消费掉、然后无处输出。

**修复（任务书方案一：发送前保证整帧容量）：**

新增能力查询，按流给出帧样本数：

```cpp
virtual uint32_t get_max_frame_samples() const { return 0; }   // 0 = 不参与检查
```

- ATRAC9 返回 `info->frameSamples`
- MP3 返回本流版本的 1152 或 576
- AAC 返回 0 —— 它在 swr 里暂存，容量不足不丢帧

调用方在 send 前按真实帧大小检查，不够就不消费 ES。

**本轮自查发现的 bug（重要）：** 初版写成了

```cpp
if (frame_bytes == 0) break;      // 错误：把"退出检查"当成"不能交付"
```

`frame_bytes == 0` 正是 AAC 的情况，于是每个包都在 send 前被 break，**语音完全消失**。
用户实测发现（BGM 正常、语音无声）。已改为 `if (frame_samples != 0) { ...检查... }`，
并补 5 项针对性回归测试。

### A4 (P1) — ClearContext 重建失败仍交付旧流残留

**复审指出：** 重建失败时只告警，旧 context 与旧 delay 都还在，后续可能把上一条流的数据
当成新流交付。

**修复：** 失败即置 `resampler_broken`（send 拒绝、receive 不产出），只有重建成功才清除。

### C2 (P0) — side-table 生命周期保护不完整

**复审指出三点：**

1. `system_states` 的值是 `unique_ptr`，`VoiceScheduler&` 来自其中；`release_host_state()` erase 后
   引用连同 scheduler 与 mutex 一起销毁。
2. `sceNgsSystemRelease` 在局部作用域里等待 update 结束，离开作用域后才调用 `release_system()` ——
   等待与 teardown 之间锁已释放。
3. 仍有入口未获保护：`sceNgsVoiceGetOutputPatch`、`find_patch_source_voice`、
   `sceNgsPatchRemoveRouting`、`Voice::remove_patch`。

**修复：**

| 点 | 做法 |
|---|---|
| 1 | `system_states` 改 `shared_ptr<SystemHostState>`；新增 `System::host_state()` 交出共享所有权；访问者持有一个局部变量 |
| 2 | teardown 移入同一锁作用域，与等待共用 |
| 3 | `NgsVoiceAccess` 覆盖 **7 处**（原 4 处 + GetOutputPatch + PatchCreateRouting + PatchRemoveRouting）|

`SystemHostState` 移到 `scheduler.h`，使头文件与实现命名同一个类型（原先在 ngs.cpp 的匿名命名空间里，
与头文件的前置声明不是同一类型）。

`sceNgsVoiceInit` 的 ACTIVE 状态检查也移入锁内 —— 该字段由 `VoiceScheduler::update` 写入，
锁外读取可能看到过期状态。

`sceNgsPatchRemoveRouting` 改为先用 `patch->source` 确定归属系统，在锁内搜索，
而不是锁外搜索完再补锁。

### C4 (P1) — Envelope 全零时长循环

**复审指出：** 若 loop 区间内所有点都是零时长，会从末尾回到 uLoopStart，再次遇到零时长点，
永远无法离开 while。另外 release + 零时长段可能除零。

**修复：**

```cpp
int32_t instant_steps = 0;
while (!state->nReleasing && instant_steps < num_points) { ... }
// 达到上限则保持当前振幅
```

插值与时间累加都加 `segment_len > 0` 守卫。

### 第四轮验证结果

| 状态 | 耗时 | 日志行数 | 编译错误 | exe SHA-256 前缀 | 运行 |
|---|---|---|---|---|---|
| PR A 单独 | 5.8 分 | 199,728 | **0** | `5BF0DCDF` | ❌ 上游已崩溃（测试依赖）|
| PR C 单独 | 6.3 分 | 248,469 | **0** | `F315EC12` | ✅ **正常启动，半速** |
| A+C 联合 | 6.0 分 | 199,934 | **0** | `3ECDE439` | ✅ **语音、BGM 全部正常** |

### 第四轮专项测试（23 项全通过）

```
1. MP3 容量按版本        5 PASS  （含 R3 的 MPEG-1 越界回归）
2. Envelope 全零循环     5 PASS
3. release 除零          3 PASS
4. FFmpeg s16p 实测      5 PASS
5. opt-out decoder 放行  5 PASS  ← 针对本轮语音消失 bug
```

### 第四轮的流程问题（自查）

| 问题 | 原因 | 处理 |
|---|---|---|
| **语音消失** | `frame_bytes == 0` 被当成"不能交付"，AAC 全部被 break | 已修 + 5 项回归测试 |
| `LNK1181 shader.lib` | 两个 ninja 实例并发操作同一构建树 | 严格单实例 |
| `LNK2001 Mp3DecoderState` | 并发导致 mtime 乱序，obj 比源码旧 | 清理 obj + lib |
| **误删 vcpkg/FFmpeg/discord 导入库** | 清理命令递归了整个 build 目录 | 从 zip 恢复；清理范围限定 `vita3k/` + `tools/` |

**已确立的清理纪律：** 只清 `vita3k/` 与 `tools/` 下的 `*.obj`/`*.pdb`/`*.lib`，
绝不触碰 `external/`、`vcpkg_installed/`、`bin/`、`external/*.zip`。
每轮清理后先 `--dry-run` 验证依赖完整再构建。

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