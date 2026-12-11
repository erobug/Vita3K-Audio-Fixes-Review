# R37 构建与验证记录

本文件按预审复核第五部分的要求，把「本地工作树已改 / 已进补丁 / 已构建 / 已实机验证 / 已推上游」
五种状态分开记录，不混为一谈。

---

## 一、状态矩阵

| 项 | 状态 | 证据 |
|---|---|---|
| 两处生产修复已进 C 线补丁 | **是** | `patches/commits/c-ngs/0042-*.patch`，C 线 42 个提交 |
| 合并补丁已重新生成 | **是** | `patches/fix-ngs-state-dsp.patch`，23 文件 / 4894 行 |
| 补丁系列已校验 | **是** | `tools/verify_c_series.sh`，42/42 应用，23 文件逐字节一致 |
| 已从干净基线全量重建 | **是** | 见下「二、构建」 |
| 全套测试通过 | **是** | 508 断言 / 18 套件 / 0 失败 |
| clang-format 通过 | **是** | 23 个触及文件全部 `--dry-run --Werror` 通过 |
| C 线包实机验证 | **是** | 用户实测通过（桌面 `Vita3K_R37_C_FIXES`） |
| A+C 包实机验证 | **是** | 用户实测通过（桌面 `Vita3K_R37_AC_0A95306A`） |
| 已推送上游 PR | **是**（本轮末尾） | #4576 head = `1ded0f91`（`d8efc044..1ded0f91`） |

**推送经过。** 本轮前段用户授权范围是代码与测试修复，不含推送，所以当时记录为"未推送"。
本轮末尾用户明确声明「推pr」后，C42 推送至 #4576；A 线 #4577 此前已在 `c501be38`。
推送不改变任何代码内容，只改变交付位置。

---

## 二、构建

### 构建命令（原样）

```bat
call "…\VC\Auxiliary\Build\vcvars64.bat"
cd /d F:\Github\Vita3K
git checkout pr-c-ngs
cd /d F:\Github\Vita3K\build\ci-windows-msvc
del /s /q vita3k\*.obj & del /s /q vita3k\*.pdb & del /s /q vita3k\*.lib
del /s /q tools\*.obj  & del /s /q tools\*.pdb  & del /s /q tools\*.lib
ninja -f build-Release.ninja
```

### 构建事实

| 项 | 值 |
|---|---|
| 源码树 | `F:\Github\Vita3K`，分支 `pr-c-ngs` |
| 提交 | `1ded0f91`（C42） |
| 工作树 | **干净**（`git status --short` 为空，见日志第 7 行） |
| 配置 | `build-Release.ninja`（Release） |
| 旧对象清理 | 已删除 `.obj` / `.pdb` / `.lib`（vita3k + tools） |
| BUILD_EXIT | **0** |
| 编译错误 | 无 `error C` / `error LNK` / `ninja: build stopped` |
| 日志 | `r37c-final.log`（199902 行） |
| 产物版本串 | `Vita3K v0.2.1 4592-1ded0f91-erobug/pr-c-ngs` |
| exe 大小 | 33,350,656 字节 |

### 为什么这一条对本轮重要

复核第五部分指出：R37 先前记录的版本串仍是 `4591-d8efc044`，却声称构建时含未提交的工作树修改，
无法复现。这个批评成立——版本串由 `git rev-parse HEAD` 生成（`cmake/version.cmake`），
工作树改动**不进版本串**，所以那样的记录既不能证明构建过什么，也不能供他人复现。

现在两处修复已在 C42 里，构建结果 `4592-1ded0f91` 与源码树一一对应，任何人 checkout
`1ded0f91` 重跑同一命令即可得到同一份代码。

### 补丁系列 = 被构建的那棵树（整树相等，不只是那 23 个文件）

复核第七部分第 5 条要求「从干净基线重新应用并构建」。比重新构建更强的证明是证明
**两者是同一棵树**，那样构建 `1ded0f91` 就等于构建了补丁系列。

在干净基线 `f58ed333` 的独立 worktree 里逐条应用全部 42 个补丁，然后与 `1ded0f91` 整树比较：

```text
baseline dirty entries: 0
applied: 42 / 42
--- git diff 1ded0f91 (empty means identical tree) ---
IDENTICAL: applied tree == 1ded0f91
RESULT=IDENTICAL
```

`git diff` 为空意味着应用结果与被构建的分支**没有任何文件差异**——不只那 23 个文件，
而是整棵树。所以第二节那次 `BUILD_EXIT=0` 同时也是补丁系列的构建证明，
不需要再跑一遍 20 分钟的编译。

---

## 三、测试

用仓库自带的 `tests/run-*.bat` 全套执行（`run-negative-control.bat` 按设计排除，
它故意让模型失败，计入会误报为回归）。

| 套件 | 断言 | 失败 | 退出码 |
|---|---:|---:|---:|
| boundary_math_test | 84 | 0 | 0 |
| codec_partly_decode_test | 67 | 0 | 0 |
| decoder_lock_drain_test | 24 | 0 | 0 |
| envelope_lifecycle_test | 14 | 0 | 0 |
| envelope_release_test | 41 | 0 | 0 |
| envelope_replay_test | 9 | 0 | 0 |
| envelope_segment_test | 32 | 0 | 0 |
| lifecycle_order_test | 17 | 0 | 0 |
| lifecycle_test | 14 | 0 | 0 |
| module_pass_test | 20 | 0 | 0 |
| mp3_frame_size_test | 56 | 0 | 0 |
| patch_lifecycle_test | 56 | 0 | 0 |
| rack_addressing_test | 11 | 0 | 0 |
| rack_release_wait_test | 12 | 0 | 0 |
| scheduler_release_test | 51 | 0 | 0 |
| ffmpeg_probe / probe_pole_corner / probe_tail_energy | 0（探针，不断言） | 0 | 0 |
| **合计** | **508** | **0** | **0** |

此前文档写的「494 断言」是 R36 前的旧值，本轮实测为 **508**。差异来源：`patch_lifecycle_test`
40 → 56（第 10 节补完整生命周期、第 12 节改为无符号模型 + 边界断言）。

---

## 四、证据等级（必须分开读）

| 类型 | 覆盖了什么 | 不能证明什么 |
|---|---|---|
| **模型测试**（`tests/*.c(pp)`） | 决策逻辑本身 | **不链接 Vita3K**。模型可漂移而仍打印 PASS；生产代码是否调用该逻辑不受检验 |
| **补丁校验**（`tools/verify_c_series.sh`） | 补丁系列与分支表达同一份字节 | 不证明代码正确，只证明交付物与声称一致 |
| **构建** | 该提交在 MSVC Release 下编译链接通过 | 不证明运行时行为 |
| **实机** | 用户报告两个包在该游戏下播放正常 | 未逐项归因到具体修复；C 与 A+C 各一次，无回归对照 |

`patch_lifecycle_test` 中第 10 节描述的是**生产决策的顺序与所有权**，仍是独立模型。

---

## 五、未决项

### AAC 采样率 Major —— 保持未决

不为了清空审查列表而关闭。当前已知事实（全部来自实测日志）：

- guest 声明 **24000 Hz / 1 声道**
- 解码器报告 **48000 Hz / 2 声道**
- 每帧 **2048 样本**（2048 @ 48 kHz = 42.7 ms，2048 @ 24 kHz = 85.3 ms）
- **pass-through 有实机正常播放证据**
- **48000 → 24000 的转换曾导致静音**
- **尚未确定** guest 是否把 `DecoderQuery::SAMPLE_RATE` 当作实际播放时钟

先前那句「实机语音正常 ⇒ guest 没有按声明的 24 kHz 播放」是**推断，不是结论**，
已在 `docs/CHANGELOG.md` R34 节撤回，`docs/current-task.md` 同步更正。

**不会**重新引入未经实机验证的采样率转换。

### 其他

- 测试是独立模型，评估连到生产路径的工作未做
- #4576 两个 thread（`l-xM7CFLQR`、`l-xM7CFLQX`）保持 unresolved，等修复进入 PR 后再关
