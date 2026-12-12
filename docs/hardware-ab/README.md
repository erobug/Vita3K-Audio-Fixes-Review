# AAC drain 实机 A/B 测试：构建交付

对应 `major.md`（2,689 B，2026-12-12 06:34:32，SHA-256 `e1b841cb98ad9bdbad74c78052373dc3fca2dc2721e2daf4ccb4a6423f6cfb12`）。

**构建准备已完成；第一轮实机测试已由用户完成，结果见 `results-r1.md`。**

结论摘要：直通方案下两组均正常速度、无停声，且逐项行为完全相同
（该路径 `swr_get_delay()` 恒为 0，drain 候选从未触发）。

后续在实验构建上把速率转换恢复后，差异才显现：旧 drain 判断**语音消失**（4 条记录即停），
新判断**约 2 倍速**（1.92×）。这说明候选补丁确实修好了卡死，但**转换方向本身是错的** ——
输出端口按 48 kHz 消费，直通交付 2048 样本/帧才是正确的。

**时钟判定的定案证据**：用户指定播放三段 SBR 对白语音，日志三段一一对应
（起止偏差 −1.49 ~ +0.18 s）。以 `NGS src` 起点到最后一个 buffer 消费完成计，
三段 PCM 时长 ÷ 墙钟 = **1.00048 / 1.00029 / 1.00091**，即**约 1.000×**，听感完全正常。
详见 `clock-determination.md` 6.3 节。

同一条链上，**来源关系成立**（32 kHz voice 播的就是那几个 SBR 解码器的输出），
但**字节同一性不成立**（地址不同、哈希零命中），中间处理未追踪 —— 按决定留为开放问题。

---

## 一、先说一个必须先确认的口径问题

`major.md` §二 把 A 组称为「NGS-only 对照版」，并要求「保留原有 AAC drain 判断逻辑」。
这个前提在代码中不成立：**base 树上根本没有 AAC drain 逻辑**。

| 检查项 | base `3565ddeb` 实测 |
|:--|:--|
| `aac.cpp` 行数 | 115（PR A 之后是 448） |
| `has_drainable_output` 全树出现次数 | 0 |
| `drain_exhausted` / `progress_count` / `resampler_broken` | 0 / 0 / 0 |
| `SceAudiodecUser.cpp` 中 drain / `swr_get_delay` | 0 |

整套 drain 机制由 PR A 的 17 个提交引入。AAC drain 候选补丁实测**无法应用到 NGS-only 树**：

```
error: patch failed: vita3k/codec/include/codec/state.h:436
error: vita3k/codec/include/codec/state.h: patch does not apply
error: patch failed: vita3k/codec/src/aac.cpp:209
error: vita3k/codec/src/aac.cpp: patch does not apply
```

按 §三.3「两组只在 AAC drain 候选修改上存在差异」这一硬约束，实际构造为：

- **A** = base + NGS 补丁 + PR A 的 codec 系列，**不含** drain 候选
  （其「原有 AAC drain 判断逻辑」= PR A 的 `swr_get_delay() > 0` 版本）
- **B** = A + drain 候选

PR A 属于 §二 所说的「其他代码」，两组共有。**字面的 NGS-only 版本无法满足 §三.3**；
若确实需要「无 PR A」的纯 NGS 组，那测的是整个 AAC 系列的增量效果，
无法归因到 drain 补丁本身 —— 这是另一种实验，需要重新确认口径。

详见 `diff-audit.md` 第一节。

## 二、两套构建

| | A 组 | B 组 |
|:--|:--|:--|
| 分支 | `ab-base` | `ab-cand` |
| 提交 | `cd2681284587267d3a63ce27dbd2f9b03b004dcc` | `c5f26ffb066849e6570b056fa59543c348a5f727` |
| 构建目录 | `build/ab-a`（独立全新配置，8.6 G） | `build/ab-b`（独立全新配置，8.6 G） |
| exe 大小 | 33,364,992 B | 33,364,992 B |
| **exe SHA-256** | `56f1a820351ecf3c685b0d2f1949d2a41f12ccc94077e9030cc65c842023ea3d` | `dec5aa8416f66597300fe6f774e8d582900f91db0f34ce58ff75e87124b8ef92` |
| 打包位置 | `C:\Users\28940\Desktop\Vita3K_AB\A`（93 M，20 个条目） | `C:\Users\28940\Desktop\Vita3K_AB\B`（93 M，20 个条目） |
| 构建退出码 | 0 | 0 |
| 编译错误 | 0 | 0 |

两个 exe 大小完全相同但哈希不同 —— 差异只有 52 行源码对应的少数几条指令，符合预期。

**启动前务必用 `certutil -hashfile Vita3K.exe SHA256` 核对，用错版本整轮结论作废。**

## 三、补丁标识

| 项 | 值 |
|:--|:--|
| base | `f58ed333` |
| NGS 补丁（46 个提交） | `3565ddebc80674469eb743a135cb818a7631d426` |
| codec 系列 PR A（17 个提交） | `9a6f4ed1ce7b81333dbf417332c02b669bd3c76c` |
| AAC drain 候选（原始） | `98f79f4d` |
| AAC drain 候选（本轮 rebase 后） | `c5f26ffb` |
| A/B 差异内容 SHA-256 | `27c39c2bcbf2aaa224ebdc1aa3ce451aa8e1e27e67f60ecc8603d58eccf8f541` |

## 四、A/B 差异审计（§三 逐条）

| §三 要求 | 结论 |
|:--|:--|
| 1. 相同 NGS 补丁 SHA | ✅ 两组都包含 `3565ddeb` |
| 2. 相同其他音频补丁 | ✅ 两组都包含 `9a6f4ed1` |
| 3. 只在 drain 候选上有差异 | ✅ 2 文件 **52 增 0 删**，5 个 hunk |
| 4. 文件重叠检查 | ✅ NGS 23 文件与 `aac.cpp`/`state.h`/`SceAudiodecUser.cpp` **交集为空** |
| 5. 输出完整 diff | ✅ `ab-diff.patch`（95 行） |
| 6. 独立干净构建目录 | ✅ 两个全新 cmake 配置 + 全量编译 |

文件数交叉验证：NGS 23 + PR A 6 = 29，合并后 `git diff --name-only f58ed333 ab-base` 也是 29 —— 无交集。

完整审计见 `diff-audit.md`。

## 五、一个共享的诊断改动

§五 要求的逐次 `receive()` 字段当前代码**不输出**，不补就无法回答
「候选版是否在空 drain 后正确结束本轮 drain」。

因此增加诊断提交 `cd268128`，**同时应用到 A 和 B**：

- 只加一条 `LOG_INFO`，不改变任何判定逻辑；
- 两组完全一致，在对比中相互抵消；
- A/B 差异仍然只有那 52 行。

`drain_exhausted` 未单独打印（它只存在于 B 组，引用它会让两棵树相差不止 drain 补丁）。
B 组该标志可由日志推导：`drainable=0` 且同行 `feedable=0`、`delay>0` 即为其为真。

## 六、文档索引

| 文件 | 内容 |
|:--|:--|
| `diff-audit.md` | §三 完整差异审计与冲突说明 |
| `ab-diff.patch` | A/B 完整 diff（95 行） |
| `test-procedure.md` | §四 操作步骤 + §五 日志采集 |
| `../../tools/hardware-ab/analyse-ab-logs.py` | 从日志重算全部结论的脚本 |
| `recording-template.md` | §七 录音与结果记录模板 |
| `results-r1.md` | 第一轮实机结果与分析（PCSG01124） |
| `clock-determination.md` | **时钟判定：六轮采集整合，CodeRabbit Major 的证据** |
| `experiment-rate-restore.md` | 恢复速率转换的实验方案 + 结果 |
| `experiment-ngs-clock.md` | 加测：NGS 侧时钟与声明速率探针 |
| `experiment-correlation.md` | 关联验证：AAC 输出 ↔ NGS 输入缓冲区（**已完成，含一次运行三段对白**）|
| `logs/*.log` | **十三份**原始日志，全部逐字节归档、可复核（清单见下）|

原始日志清单：

| 文件 | 轮次 | 大小 | 说明 |
|:--|:--|--:|:--|
| `diag-aac-port-4titles.log` | 一 | 507,817 | 4 标题、87 条 AAC 流配置 |
| `diag-audiopath-3titles.log` | 二 | 402,810 | 3 标题 + AudioOut 端口/提交探针 |
| `A.log` / `B.log` | 三 | 299,029 / 271,143 | PCSG01124 直通 A/B 两组 |
| `PCSH00054-pass.log` | 三 | 732,746 | PCSH00054 直通（16k/48k 两档并存）|
| `xc-old-48to24.log` / `xc-new-48to24.log` | 四 | 77,462 / 115,875 | 转换场景下旧/新 drain 判断 |
| `diag-ngs-PCSG01124.log` / `diag-ngs-PCSG01183.log` | 五 | 232,398 / 159,216 | NGS 时钟探针 |
| `diag-ngs-3titles.log` | 五 | 446,044 | 3 标题同一次会话 |
| `diag-corr-PCSH00054-run1.log` | 六 | 1,883,207 | 关联探针首次运行（哈希取样过早）|
| `diag-corr-PCSH00054-run2.log` | 六 | 5,101,192 | 修正后哈希，用于内容比对 |
| `diag-corr-PCSH00054-run3.log` | 六 | 5,919,137 | **三段对白定案运行** |

## 七、构建过程中遇到并已解决的问题

记录下来，便于复现：

1. **Qt6 不在 vcpkg 里**，位于 `C:\Qt\6.11.0\msvc2022_64`，必须显式放到
   `CMAKE_PREFIX_PATH`，否则 configure 停在 `cmake/qt6.cmake:22`。
2. **`external/CMakeLists.txt` 会联网下载 Discord Game SDK**，本机超时失败。
   改为从原构建目录预置 `discord_game_sdk.zip` 与解包目录；这是下载产物，
   两组相同、与补丁无关。
3. **日志路径陷阱**：脚本里先 `cd` 再写相对路径的日志，会落到仓库工作树里污染 `git status`。
   改成绝对路径。

## 八、结论边界（§六，原样保留）

- 只有 A、B 两组差异才可用于评估 drain 补丁的增量效果。
- 若 A 组已不再复现停声 → 只能记录为「当前组合下无法复现」，
  **不得**声称 drain 修复已通过实机验证。
- 若 B 组修复停声但仍半速 → 两个独立问题，分别记录。
- 不修改采样率策略。
- 不推送正式仓库 `Vita3K/Vita3K`，不更新或关闭 upstream PR #4577。

## 九、本轮**没有**做的事

- 没有运行任何实机测试。
- 没有修改候选补丁的任何生产逻辑（仍为 +52/-0）。
- 没有推送正式仓库。
- 没有更新或关闭 PR #4577。

## 十、下一步（由用户操作）

1. 核对两个 exe 的 SHA-256；
2. 确认日志级别为 Trace/Info；
3. 按 `test-procedure.md` 交替测试 A1 B1 A2 B2 A3 B3；
4. 用 `recording-template.md` 边测边记。
