# A/B 差异审计

对应 `major.md` §三。目标是证明两套构建之间**只**存在 AAC drain 候选补丁的差异，
任何其他差别都会让实机对比失去归因能力。

## 一、先报告一个必须先解决的冲突

`major.md` §二 把 A 组称为「NGS-only 对照版」，并要求「保留原有 AAC drain 判断逻辑」。
**这个前提在代码库中不成立。**

证据：

| 检查项 | base (`3565ddeb`) 实测 |
|:--|:--|
| `vita3k/codec/src/aac.cpp` 行数 | **115 行** |
| `has_drainable_output` 出现次数（全树） | **0** |
| `drain_exhausted` | 0 |
| `progress_count` | 0 |
| `resampler_broken` | 0 |
| `SceAudiodecUser.cpp` 中的 drain / `swr_get_delay` | **0 处** |
| `AacDecoderState` 的方法 | 只有 `get` / `send` / `receive` / `get_es_size` |

整套 AAC drain 机制（`has_drainable_output()`、`progress_count`、`resampler_broken`、
`output_capacity`、容量计算 `fits`）**全部由 PR A 的 17 个提交引入**：`aac.cpp` 从 115 行
长到 448 行，`SceAudiodecUser.cpp` 新增 371 行。

因此：

- NGS-only 树上**不存在**「原有的 AAC drain 判断逻辑」可供保留；
- AAC drain 候选补丁无法应用到 NGS-only 树，实测 `git apply --check` 在两个文件上都失败：

```
error: patch failed: vita3k/codec/include/codec/state.h:436
error: vita3k/codec/include/codec/state.h: patch does not apply
error: patch failed: vita3k/codec/src/aac.cpp:209
error: vita3k/codec/src/aac.cpp: patch does not apply
```

**这不是移植能解决的问题**：候选补丁修改的是 `has_drainable_output()` 的判定依据，
而该函数在 base 上不存在。在 base 上「移植」等于重新实现整套机制，是新的生产改动，
需要新一轮完整测试，不属于本轮范围。

### 采用的构造

按 §三.3「两组只在 AAC drain 候选修改上存在差异」这一硬约束，采用：

- **A（`ab-base`）** = base + NGS 补丁 + PR A 的 codec 系列，**不含** drain 候选。
  这里的 AAC drain 判断逻辑是 PR A 的「原来那一版」，即基于 `swr_get_delay() > 0`。
- **B（`ab-cand`）** = A + drain 候选补丁。

这与 §二「B 与 A 使用完全相同的 NGS 补丁**和其他代码**」一致：PR A 属于「其他代码」，两组共有。
与「NGS-only」这个字面名称的出入已在上面说明 —— 字面版本无法满足 §三.3。

**如果用户实际想要的是「无 PR A 的纯 NGS 组」，那只能测「整个 AAC 系列」的增量效果，
无法归因到 drain 补丁本身。这是两种不同的实验，需要重新确认口径。**

## 二、审计结论（逐条对应 §三）

### 1. 两组使用相同的 NGS 补丁 SHA ✅

- NGS 分支头：`3565ddebc80674469eb743a135cb818a7631d426`（46 个提交）
- `ab-base` 包含该提交：是
- `ab-cand` 包含该提交：是

### 2. 两组使用相同的其他音频补丁 ✅

- PR A 头：`9a6f4ed1ce7b81333dbf417332c02b669bd3c76c`（17 个提交）
- `ab-base` 包含：是
- `ab-cand` 包含：是

两组都从同一个合并提交 `ab-base` 出发，`ab-cand` 是它的直接子提交。

### 3. 只在 AAC drain 候选上存在差异 ✅

```
$ git diff --stat ab-base ab-cand
 vita3k/codec/include/codec/state.h | 20 ++++++++++++++++++++
 vita3k/codec/src/aac.cpp           | 32 ++++++++++++++++++++++++++++++++
 2 files changed, 52 insertions(+)
```

- 差异文件数：**2**
- 新增行：**52**，删除行：**0**，hunk 数：**5**
- 内容 SHA-256（剥离 git blob 哈希与 hunk 行号）：`27c39c2bcbf2aaa224ebdc1aa3ce451aa8e1e27e67f60ecc8603d58eccf8f541`
- 与候选补丁 `9a6f4ed1..98f79f4d` **逐行一致**（仅 `index` 行与 `@@` 行号因诊断提交而变）

五个 hunk 的落点：

| 位置 | 作用 |
|:--|:--|
| `state.h` `AacDecoderState` | 新增 `drain_exhausted` 字段 |
| `aac.cpp` `send()` | 新帧到达时清除该标志 |
| `aac.cpp` `flush()` | 重建后清除该标志 |
| `aac.cpp` `has_drainable_output()` | 已观测到空 drain 则返回 false |
| `aac.cpp` `receive()` | 记录本次是否真的问过 resampler |

### 4. 文件重叠检查 ✅

NGS 补丁触及 23 个文件，全部在 `vita3k/ngs/**` 与 `vita3k/modules/SceNgsUser/`。
与 `aac.cpp`、`state.h`、`SceAudiodecUser.cpp` 的交集为**空**：

```
$ git diff --name-only f58ed333 3565ddeb | grep -E "aac\.cpp|state\.h|SceAudiodecUser\.cpp"
(无输出)
```

因此不存在需要逐 hunk 检查的重叠。

文件数交叉验证：NGS 23 个 + PR A 6 个 = 29 个，合并后实际 `git diff --name-only f58ed333 ab-base`
也是 **29** 个 —— 集合无交集，与上面的空交集结论吻合。

### 5. A/B 完整 diff ✅

完整 diff 见 `ab-diff.patch`（95 行）。

### 6. 独立干净构建目录 ✅

`build/ab-a` 与 `build/ab-b`，各自独立 `cmake` 配置、独立全量编译，互不复用目标文件。
两个目录都不使用仓库原有的 `build/ci-windows-msvc`。

## 三、一个必须说明的共享改动

§五 要求的逐次 `receive()` 诊断字段（`produced` / `fits` / `consumed` / `frame_feedable` /
`progress_count` / `swr_get_delay()` / `drainable`）在当前代码中**并不输出**，不补就无法回答
「候选版是否在空 drain 后正确结束本轮 drain」。

因此增加了一个诊断提交 `cd268128`（`diag: trace AAC receive decisions for the A/B hardware run`），
**同时应用到 A 和 B**：

- 它不改变任何判定逻辑，只增加一条 `LOG_INFO`；
- 两组完全一致，因此在 A/B 对比中相互抵消；
- `ab-base` 与 `ab-cand` 的差异仍然只有上面那 52 行。

**`drain_exhausted` 没有单独打印。** 原因：该字段只存在于 B 组，若在诊断代码里引用它，
两棵树就会相差不止 drain 候选补丁，违反 §三.3。B 组的该标志可由日志推导：
`drainable=0` 且同一行 `feedable=0`、`delay>0` 时，即为 `drain_exhausted=true`。
