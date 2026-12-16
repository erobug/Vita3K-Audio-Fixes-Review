# BGM 循环修复资料索引

本目录收录一项独立于 PR A / PR C 的发现与修复：**部分 Vita 游戏 BGM 的 `smpl.loop_end`
距音频数据末尾不足一个 ATRAC9 superframe（1024 samples），导致每首 BGM 只播一遍**。
修复在**资源侧**（修改 `Bgm.dat`），不涉及模拟器代码。

---

## 一、一句话结论

规则（在 PCSG00921 曲目 #3 上经 7 组实验确定）：

```
margin = (data_size // block_align) * 1024 - loop_end

margin >= 1024   -> 循环
margin <  1024   -> 播一遍后停止
```

修复：仅对 `margin < 1024` 的曲目，把 `loop_end` 改为 `(loop_end // 1024) * 1024`
（此时等价于 `cap - 1024`，`cap = (data_size // block_align) * 1024`），修改后
`margin` 恰为 1024。只改 `loop_end` 一个 4 字节字段，文件大小与其它字段不变。

**归责口径（2026-12-16 已按 EXP4648 更正）：** 资源侧 `loop_end` 修复是有效的规避手段；
**真正的模拟器侧根因是 `SceAudiodecInfo::bit_rate` 单位错误（bps 当 kbps，#4648）** ——
一行 `/ 1000` 修复后，**原始未修改的 `Bgm.dat` 即可正常循环**。
详见 [`EXP4648_AT9_BITRATE_FIX.md`](EXP4648_AT9_BITRATE_FIX.md)。
硬件行为仍未知（未做硬件实测）。

---

## 二、已确定与未确定

### 已证实

| 项 | 证据 |
|---|---|
| `margin < 1024` 不循环 | PCSG00921 曲目 #3 的 7 组实验；边界精确（1023 停 / 1024 循环） |
| `loop_end % 256` / `% 1024` 对齐无关 | 同一组实验；旧「帧边界对齐」说法**已作废** |
| 每 block 1024 samples | 5 个游戏 369 首 + PCSG00921 44 首 + PCSG01157 33 首逐曲核对 |
| 模拟器侧账目正确 | PCSG00921 ATRAC9 路径审计：`es_size_used = sf_left_before` |
| 修复有效 | exp_h / exp_j2（2.67 轮循环，24,588 次解码）；PCSG00921 实机循环正常且无卡顿 |
| **模拟器侧根因（#4648）** | `bit_rate` 单位错误；一行 `/ 1000` 修复后**原始** `Bgm.dat` 循环正常（EXP4648）|

### 高度可能

| 项 | 证据 |
|---|---|
| 起源为 ATRAC9 superframe 边界 | 1024 samples = 1 superframe；边界恰在 1024 |
| 音频工具链系统性缺陷 | 7 个游戏、446 首带 `smpl` 曲目全部 `loop_end - fact[0] = +255` |

### 尚未确定

| 项 | 说明 |
|---|---|
| 真实硬件行为 | 无硬件实测。若硬件也不循环，则这些作品在实机上同样只播一遍 |
| `+255` 偏移的确切含义 | 固定出现在 7 个游戏 446 首曲目上，来源未查明 |

**注意区分：** 模拟器侧审计「未发现缺陷」不等于「证明模拟器无缺陷」，最终归责需要
硬件证据。资源侧修复不依赖该结论：它只让 `margin` 满足规则，且已通过解码器实测。

---

## 三、文档导航

| 文件 | 内容 |
|---|---|
| [`PCSG00921_LOOP_ROOT_CAUSE_FINAL.md`](PCSG00921_LOOP_ROOT_CAUSE_FINAL.md) | **权威根因文档**：7 组实验、1024 边界、模拟器账目、修复公式、归责表 |
| [`CORRECTION_STUTTER_WAS_PROBE.md`](CORRECTION_STUTTER_WAS_PROBE.md) | **权威更正**：M39–M41 的卡顿是诊断探针的 VirtualProtect 页错误，不是修复的副作用；全部作废结论列表 |
| [`EXP4648_AT9_BITRATE_FIX.md`](EXP4648_AT9_BITRATE_FIX.md) | **模拟器侧根因与最终修复**：`bit_rate` 单位错误（#4648）、EXP4648 实验、`v6-baseline` 落地 |
| [`BGM_EXPERIMENTS_MANIFEST.md`](BGM_EXPERIMENTS_MANIFEST.md) | PCSG00921 实验文件清单、曲目 #3 参数、exp_j / exp_j2 结果、恢复方法 |
| [`BGM_LOOPFIX_README.md`](BGM_LOOPFIX_README.md) | PCSG00921 交付说明：机制、安装、预期、技术附录、工具入口 |
| [`PCSG01157_LOOPFIX_README.md`](PCSG01157_LOOPFIX_README.md) | PCSG01157：同源缺陷（同 `+255`），33 首修复、差异 58 字节、生成脚本 |
| [`BGM_LOOPFIX_5GAMES_README.md`](BGM_LOOPFIX_5GAMES_README.md) | 五作（PCSG00992 / 01124 / 01211 / 01212 / PCSH00275）总说明、369 首修复、134 首小音效取舍 |
| [`BGM_LOOPFIX_5GAMES_DETAIL.md`](BGM_LOOPFIX_5GAMES_DETAIL.md) | 五作逐曲明细：每首曲目 `loop_end` 前后值、余量、减少量 |

阅读顺序建议：根因最终文档 → 更正说明 → 各游戏说明。**只把上面的「权威」两份当结论，
其余文档中涉及「帧边界对齐」「模拟器缺陷已排除」「卡顿由修复引起」的历史表述均以更正与
根因文档为准。**

---

## 四、工具脚本

参数化后的脚本在 [`tools/bgm-loop-fix/`](../../tools/bgm-loop-fix/)，用法与脚本对照见
[`tools/bgm-loop-fix/README.md`](../../tools/bgm-loop-fix/README.md)。

| 脚本 | 作用 | 是否修改文件 |
|---|---|---|
| `loopfix_five_games.py` | 五作一键修复/回退（`--apply`、`--skip-tiny`） | 是（`--apply` 时写 `Bgm.dat` 并回填 `.orig`） |
| `p1157_scan2.py` / `p1157_fix.py` | PCSG01157 扫描审计 / 生成修复副本 | 否（`fix` 只写输出文件） |
| `bgm_align_loops.py` | PCSG00921 生成修复副本（按 `BgmInfo.dat`） | 否（只写输出文件） |
| `bgm_margin_audit.py` / `bgm_fmt_verify.py` | PCSG00921 余量审计 / 格式校验 | 否 |
| `verify_five_patches.py` / `verify_model_five.py` | 五作独立验证 / 模型验证 | 否（只读） |

所有脚本默认读 `%APPDATA%\Vita3K\Vita3K\ux0\app`（可用 `--ux0`/`--bgm`/`--src` 或
环境变量 `VITA3K_UX0` 覆盖），**不修改游戏文件**，除 `loopfix_five_games.py --apply`
外均只输出到当前目录或 `--out` 指定位置。

---

## 五、范围与限制（务必先读）

1. **听测范围：** 规则来自 PCSG00921 曲目 #3 的 7 组实验；PCSG00921 全 44 首已在纯 v6
   构建（`634A7EED`）+ 修复资源下实机确认 BGM 循环正常、无卡顿。PCSG01157（33 首）与
   五作 369 首**没有逐曲听测**，只做了逐曲字节级验证（余量 = 1024、差异仅在 `loop_end`、
   其它字段未变、文件大小不变、差异字节数符合预期）。
2. **134 首 0.1 秒小音效（960 字节单声道曲目）：** 循环长度由 99.7 ms 缩短到 80.0 ms，
   属于可听出的变化。它们结构上与其它曲目相同，按同一规则修复；如认为听感不对，可用
   `loopfix_five_games.py --apply --skip-tiny`（先恢复 `Bgm.dat.orig`）单独回退。
3. **`+255` 并非全部：** 还有第二个独立约束 —— `loop_end` 超出 `fact[0]` 过多时整首
   无声（`fact[0] + 255` 循环、`+100` 循环、`+466` 无声）。修复后的 `loop_end` 同时满足
   两条约束。
4. **旧结论已撤回：** M39/M40/M41 的「修复导致卡顿」是探针引入的页错误；纯 v6 构建
   （`634A7EED`）+ 修复后循环无卡顿。**不要引用旧卡顿数据。**
5. **二进制不入库：** 本仓库只放文档与脚本，不含各游戏的 `Bgm.dat` 及其修复副本。
   修复前后的 SHA-256 见各游戏文档；五作修复文件哈希见
   [`BGM_LOOPFIX_5GAMES_README.md`](BGM_LOOPFIX_5GAMES_README.md) 第四节。

---

## 六、与两个 PR 的关系

**BGM 循环失效（`smpl.loop_end` 余量不足 1024 samples）与 PR A（AAC codec）、
PR C（NGS 生命周期 + DSP）无关** —— 修复在资源侧（修改 `Bgm.dat`），不涉及模拟器代码。
PR 审查时不需要看本目录，除非审阅者关心音频资源的循环语义。
