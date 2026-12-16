# #4648：ATRAC9 `bit_rate` 单位错误 —— 模拟器侧根因与最终修复

日期：2026-12-16
游戏：PCSG00921（《下天の華 with 夢灯り 愛蔵版》）

> **本目录里此前所有「资源侧 loopfix」文档的定位需要按本篇更正：**
> 把 `Bgm.dat` 的 `loop_end` 改成 `margin >= 1024` 的办法是**规避手段**；
> 真正的根因在模拟器侧 —— `SceAudiodecInfo::bit_rate` 把 bps 当成了 kbps。
> 修掉这一行后，**原始未修改的 `Bgm.dat` 即可正常循环**。

---

## 一、结论

1. **根因**：`decoder->get(DecoderQuery::BIT_RATE)` 返回的是 **bps**（ATRAC9：`superframeSize * 8 * samplingRate / (frameSamples * framesInSuperframe)`），
   而 `SceAudiodecInfo` 期望的是 **kbps**。guest 用它来算 ATRAC9 解码环的大小，
   于是把 168,000 bps 当成了 168,000 kbps，环容量被算得过大；
   播到 BGM 循环点时欠载 —— 曲目播一遍后停止、此后静音。
2. **修复**：`vita3k/modules/SceAudiodec/SceAudiodecUser.cpp` 中
   ```cpp
   info.bit_rate = decoder->get(DecoderQuery::BIT_RATE) / 1000;
   ```
   一行。
3. **验证**：PCSG00921 用**原始未修改的 `Bgm.dat`**（SHA-256 `6dcc50b0…`）实机通过 ——
   关键 BGM 解码器解码 31,000 次、越过旧基线的 9,917 次停止点，约 3 轮循环，
   用户听感「BGM 一切正常，没有任何问题」。
4. **与资源侧修复的关系**：`margin < 1024` 规则（改 `loop_end`）是同一问题的资源侧规避。
   模拟器侧修好后不需要改资源。

---

## 二、实验：`EXP4648_PRCNGS`

实验目录：`C:/Users/28940/WorkBuddy/2026-11-16-04-26-21/EXP4648_PRCNGS/`

### 2.1 为什么基线是 `pr-c-ngs` 而不是纯 master

纯 upstream（`e59932a91` / `98f79f4db`）+ #4648 的构建在 PCSG00921 启动阶段崩溃：

```
[ngs::ReverbModule::process]: Game is using unimplemented reverb audio module
Unhandled write protected region was valid. Address=0x8
PC is 0x0
EXCEPTION_ACCESS_VIOLATION
```

PCSG00921 依赖 NGS 修复（声部布局、reverb 等），纯 master 无法跑通。
因此实验改为 **`pr-c-ngs`（自带完整 NGS 修复）+ 只打 #4648 一行补丁**。

### 2.2 基线、补丁与构建

| 项 | 值 |
|:--|:--|
| 基线分支 | `pr-c-ngs` = `3565ddebc`（46 个提交，23 个 NGS 文件）|
| 独立源码目录 | `F:/Github/vita3k-exp4648-prc`（detached worktree）|
| 唯一功能改动 | `SceAudiodecUser.cpp`：`info.bit_rate = decoder->get(DecoderQuery::BIT_RATE) / 1000;` |
| 附加诊断 | 同一文件 `[exp4648]` LOG_CRITICAL 埋点（create / 每 500 次 decode / delete），不改行为 |
| 补丁文件 | `EXP4648_PRCNGS/exp4648_4648fix.patch` |
| 构建目录 | `F:/Github/vita3k-exp4648-prc/build-prc`（全新，1169 个目标全部重编）|
| 构建日志 | `EXP4648_PRCNGS/_exp4648_build_prc.log`，`BUILD_EXIT=0` |
| 产物 | `Vita3K.exe` 33,361,408 B，SHA-256 `55bacafdc73b7e409aa5d564c9b363ac8afb89f8a4c991ef2aa769f8abf47544` |

运行条件：`Bgm.dat` 为**原始版**（`6dcc50b0…`），与 `Bgm.dat.orig` 一致；
启动 `"Vita3K.exe" -r PCSG00921 -l 3`；日志 `EXP4648_PRCNGS/vita3k_exp4648_prc.log`。

### 2.3 实测结果

- **无启动崩溃**（NGS 修复生效）。
- **#4648 修复生效的直接日志证据**：
  ```
  [15:29:48.818] [exp4648] AT9 create handle=0x4000019B raw_bps=168000 info.bit_rate=168 sr=48000 sf=448 frames=4 channels=2
  ```
  `raw_bps=168000` 经 `/1000` 后 `info.bit_rate=168`（kbps）。
- **关键 BGM 解码器 `0x40000293`**（168 kbps、双声道、48 kHz）：
  - 15:30:25.560 创建；
  - decode 调用持续增长到 **`calls=31000`**（最后一次 15:33:10.818，用户随后手动关闭）；
  - 基线（无 #4648 修复）在 **9,917 次 decode / 52.872 s** 处停止并终生静音；
  - 31,000 次 × 1024 采样 / 48 kHz ≈ 661 s 解码量，实际约 165 s ≈ **3 轮循环**；
  - 期间未被删除、无 API_FAIL、无 END_OF_DATA 停止。
- **人工确认**：用户完整听测后反馈「**BGM 一切正常，没有任何问题**」。

---

## 三、最终修复方案

落在 `v6-baseline` 分支的顶层提交：

| 项 | 值 |
|:--|:--|
| 分支 / 提交 | `v6-baseline` @ `efdcfb317`「SceAudiodec: report ATRAC9 bitrate in kbps」|
| 父提交 | `f4040d1a3`（上游 `1cc3d4b1a` + A + C）|
| 改动 | `vita3k/modules/SceAudiodec/SceAudiodecUser.cpp`：`/ 1000` 一行 + 注释 |
| 补丁存档 | `patches/fix-loopfix-4648.patch`（sha256 `6d6bc5555f908446f4eb044ef4b82008fe8b405d0622a7d4c448e6ff33a79632`）|
| 实机 | 包 `Vita3K_v6ac_loopfix_8cc14e2c`，exe `a28c932ea966c433…`，**通过**（原始 `Bgm.dat` 循环正常）|

commit message 按约定写明来源：

```
SceAudiodec: report ATRAC9 bitrate in kbps

Adapted from enthhende's fix:
https://github.com/enthhende/Vita3K-RubyParty/commit/1de95c889adf8b274576887d78a8bd515f331a62
```

**约定：之后所有构建都在 `v6-baseline` 之上单独打上这个 loopfix 补丁。**

### 与 A+C 的关系

- A+C 补丁**没有**改变 `BIT_RATE` 的语义（`atrac9.cpp` 仍返回 bps，未换算）；
- `info.bit_rate` 全文件只有这一处赋值；`/ 1000` 与 A+C 无交集、无冲突；
- `pr-c-ngs` 与原实验版本相比，`decode_audio_frames` 已被 A 重写，
  所以原 `exp4648_4648fix.patch` 的 `[exp4648]` 诊断埋点无法原样应用 ——
  **最终方案只取核心修复一行，不带诊断埋点**。

---

## 四、对旧归责口径的更正

`docs/bgm-loop-fix/README.md` 此前写「模拟器侧审计未发现缺陷；定论待硬件证据」。
现在需要更正为：

| 旧表述 | 现状 |
|:--|:--|
| 模拟器侧审计未发现缺陷 | **模拟器侧确有缺陷**：`bit_rate` 单位错误（bps 当 kbps），#4648 |
| 定论待硬件证据 | 硬件行为仍未知（未做硬件实测）；但模拟器侧缺陷已定位并实测修复通过 |
| 资源侧修复是修复 | 资源侧改动是**规避手段**；模拟器修好后原始资源循环正常 |

**保留不变的部分**：`margin < 1024` 实验结论（`loop_end` 改法）作为资源侧规避手段仍然有效，
其文档与脚本保留；「`+255` 偏移含义」「真实硬件行为」仍属未确定。

---

## 五、证据文件清单

| 文件 | 说明 |
|:--|:--|
| `C:/Users/28940/WorkBuddy/2026-11-16-04-26-21/EXP4648_PRCNGS/EXP4648_PRCNGS_REPORT.md` | 实验报告全文 |
| `.../EXP4648_PRCNGS/exp4648_4648fix.patch` | 实验补丁（含诊断埋点）|
| `.../EXP4648_PRCNGS/_exp4648_build_prc.log` | 全量构建日志 |
| `.../EXP4648_PRCNGS/vita3k_exp4648_prc.log` | 运行日志（109 行）|
| `patches/fix-loopfix-4648.patch` | **最终方案补丁**（本仓库）|
| `docs/CHANGELOG.md`「v6-baseline 对齐上游 + A+C + loopfix」 | 落地记录 |

`Bgm.dat` 实测状态：原始版（`6dcc50b0…`）保留在 AppData；loopfixed 版留档
`Bgm.dat.loopfixed`（`c68bda04…`）。
