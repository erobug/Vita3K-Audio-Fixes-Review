# Vita3K NGS / AAC 音频修复 —— PR 预审阅分支

[![upstream](https://img.shields.io/badge/upstream-f58ed333-blue)]()
[![pr](https://img.shields.io/badge/PR%20%234577%20%2F%20%234576-pushed%20A15%20%2B%20C42%2C%20C43%20C44%20local-brightgreen)]()
[![build](https://img.shields.io/badge/build-BUILD%3D0%20(A%20%2B%20C%20%2B%20A%2BC)-brightgreen)]()
[![runtime](https://img.shields.io/badge/runtime-R37%20C%20%2B%20A%2BC%20verified%20in--game-brightgreen)]()

本仓库是向 [Vita3K](https://github.com/Vita3K/Vita3K) 提交两个独立 PR 的**预审阅分支**。

- **目的：** 在正式 upstream PR 之前，给审阅者一个集中的、可逐轮追踪的审阅载体
- **不是 Vita3K 的 fork**：这里只放补丁、文档和验证证据，不放完整源码树
- **每轮修订同步推送**，`docs/CHANGELOG.md` 记录每轮改了什么、为什么改

---

## 两个 PR

| PR | 主题 | 文件 | 改动 | 解决 | 独占受益 |
|---|---|---|---|---|---|
| **A** | Codec 输出容量与帧长 | 6 | +1175 / −52 | AAC/HE-AAC 半速、卡顿、句尾截断 | `PCSG01124` |
| **C** | NGS 状态生命周期 + DSP | 23 | +3663 / −229 | NGS 启动崩溃、DSP 模块空实现 | 两个游戏的启动；`PCSG00992` 全部音频 |

统计口径：`git diff --shortstat f58ed333 <head>`。A 线 head `c501be38`（15 提交），
C 线 head `3565ddeb`（46 提交）。

两者**文件零交集、符号零互引**，可独立 apply、独立编译、独立审阅。

## 推送规则（硬性）

**推送 PR 必须由用户明确声明。** 预审通过、构建通过、实机通过，任何一项
都不构成推送上上游的许可 —— 它们只是让这一轮走到「可以交出去问」这一步。

`origin` 是 `erobug/Vita3K`，两个 PR 的 head 都指向它，所以「推 origin」
和「改 PR head」是同一件事，不存在低风险的试探性推送。

原因见 `docs/coderabbit-timeline.md` 顶部的记录。


---

## 工作流程（顺序不能颠倒）

这个预审仓库是**上游 PR 之前**的一道关。每一轮都是同一个循环：

```
    复审意见  ->  修改  ->  预审（本仓库）  ->  仍有意见则回到「修改」
                                      |
                                      +-> 预审无问题 + 实机构建就绪
                                            |
                                            +-> 交给用户，等待指令
                                                  |
                                                  +-> 用户明确声明「推」  ->  才推上游 PR
                                                                        |
                                                                        +-> CodeRabbit 提意见  ->  回到「修改」
```

要点：

- **推送 PR 必须由用户明确声明。** 这是唯一闸门。预审通过、构建通过、实机通过，
  任何一项都不构成推送许可 —— 它们只让这一轮走到「可以交出去问」这一步。
  `origin` 就是 PR 的 head 仓库，所以不存在「先推一下看看」这种低风险操作。
- **上游 PR 上的 head 落后于本仓库是常态，不是故障。** 被问到「PR 怎么没更新」时，
  先确认用户是否已经声明推送。
- **每轮都要有实机验证的二进制**，用干净全量构建（不是增量），两个配置分别构建、分别交付。
- **实机结论只写进本仓库**（README / CHANGELOG / build-logs），不提前写进 PR 描述。

当前所处位置：**预审阶段，R38**。A 15 个提交、C 44 个提交。上游 head 仍是
#4577 = A15 `c501be38`、#4576 = C42 `1ded0f91`；C43 `7a823bea` 与 C44 `3565ddeb` 均已提交，C44 已推入 #4576，
**C44 已实机通过**，按流程等声明后再推。

R38 的实机结果是两个包都跑了：C 单独（`Vita3K_R38_C_07543B9C`）与 A+C 合并
（`Vita3K_R38_AC_BE23005E`），均通过。这轮还修正了一条此前不准确的记录 ——
**`PCSG00992` 只需要 C，不需要 A**，详见下方「为什么拆成两个 PR」。

三个状态分别构建，全部 `BUILD_EXIT=0`：

| 构建 | 源码树 | 版本串 | 实机 |
|---|---|---|---|
| A 独立 | `c501be38` | `4565-c501be38` | 未测 |
| C 独立 | `1ded0f91`，**工作树干净** | `4592-1ded0f91` | **通过** |
| A+C | `0a95306a`（含 C42） | `4608-0a95306a` | **通过** |

构建通过与实机通过是两件事：A 独立包只有构建证据，C 与 A+C 各有一轮实机通过。
逐项证据见 [`docs/build-summary-r37.md`](docs/build-summary-r37.md)。

C 线这一次是**从已提交的干净树**全量重建的。此前记录的版本串 `4591-d8efc044` 与
"构建时含未提交工作树修改"互相矛盾 —— 版本串由 `git rev-parse HEAD` 生成，工作树改动
不进版本串，所以那样的记录无法复现。现在 `4592-1ded0f91` 与源码一一对应。

R27 修完了复审的三条（`init_rack` 的 `voice_count` 上界、文档旧口径、空的阈值断言），
另自己发现两处它没提的：测试的 `sizeof` 常量全错（因此那些断言是自洽而非生产验证），
以及复审举的反例 `920,350,135` 在真实尺寸下**不成立**。正确的反例是 `59,653,067`。

C31 `d0be3775` 已提交并合入联合树（76 → 84 条 boundary 断言、全套 336 PASS）。
R28 按预审修了三条（两个统计口径、一个把 `init_info->size` 说得比实际强的注释），
并发现自己一直在交付包里携带 `config.yml` 和 `gui-configs\`——那三个文件是
程序首次启动时自己生成的，不是发行物。打包不变量由 141 改为 **138**。
R28 两个包均实机通过。
R31 的三条 minor 已修完。A 线 `072badf2` 修正 ATRAC9 注释、并在 `send()` 里按包自己的
帧头拒绝版本不匹配的 MP3 包；C 线 `58757cb5` 把段推进改成宿主侧计数，并修正了 clamp 上界
被 float 截断的问题。

R32 修了 CodeRabbit 在 R31 之后提的四条（A 线 1 Major + 2 Minor，C 线 1 Minor），
随后又按预审要求补强了测试证据。**已推送（2026-12-11 18:15 左右，本地时间）：**
A11 `62267fea` → #4577，C40 `afee8bab` → #4576。

**已推送（2026-12-11 21:0x 本地）：** A15 `c501be38` → #4577，C41 `d8efc044` → #4576。

**已推送（2026-12-11 23:3x 本地）：** C42 `1ded0f91` → #4576（`d8efc044..1ded0f91`）。
C42 修掉 CodeRabbit 反证的两处缺陷（`patch_bytes` 有符号溢出、PatchOwner 生命周期）。
两个 PR 仍为 open；`unstable` 是首次贡献者的 CI 需要维护者批准运行，不是合并冲突。

**当前上游状态：A15 + C42。** 见下方「R37 最新验证状态」。

## 快速开始

```bash
git clone https://github.com/<user>/Vita3K-Audio-Fixes-Review.git
cd Vita3K-Audio-Fixes-Review

# 基线 —— 两个分支共用这一个基点，不是 7babe8b2
git clone https://github.com/Vita3K/Vita3K.git vita3k
cd vita3k && git checkout f58ed333

# 应用 PR A（15 个提交）
git checkout -b pr-a-aac f58ed333
git am ../patches/commits/a-codec/*.patch

# 应用 PR C（44 个提交，另起分支，同样基于 f58ed333）
git checkout -b pr-c-ngs f58ed333
git am ../patches/commits/c-ngs/*.patch
```

或用合并补丁：`git apply ../patches/fix-a-aac.patch`

### 校验和

| 文件 | 大小 | SHA-256 |
|---|---|---|
| `patches/fix-a-aac.patch` | 82,723 B | `6CE40D7E55FB1469ECE61D5B1B6E312A8295AB684BB44557DC883A68F004F141` |
| `patches/fix-ngs-state-dsp.patch` | 257,652 B | `5596626692b384f5fc81ffa9f87e35fbc6a417e0f7c33a70b9cee13054508486` |

补丁用 `eol=lf` 固定换行（见 `.gitattributes`），因此这些哈希在任何检出下都一致。

---

## 为什么拆成两个 PR

**实测确认的职责边界（R38 修正后的表述）：**

两个 PR 各有**独占的受益游戏**，去掉任何一个都会让某个目标游戏退回到有缺陷的状态。
这一点此前表述得不准确，R38 按实测更正。

```
C 单独（C44）→ PCSG00992 正常；PCSG01124 语音仍半速   ← C 修 NGS 启动崩溃 + DSP
A + C            → 两个游戏都正常                          ← A 再修 PCSG01124 的 AAC 半速
A 单独            → 无法运行                                ← 上游先崩，是测试依赖不是代码依赖
```

**关键事实：`PCSG00992` 不需要 A。** 它只要有 C 就能正常播放 NGS 音频。此前把「C 单独时语音
半速」写成对所有目标游戏成立，是不对的 —— 那条观察来自 `PCSG01124`，而 `PCSG00992` 的语音走的
是不经过 AAC 的路径（NGS 内部解 ATRAC9，见 `docs/build-summary-r38.md` 与下方音频路径章节）。

| 组合 | 构建 | PCSG00992 | PCSG01124 |
|---|---|---|---|
| 纯上游 | — | ❌ 启动崩溃 | ❌ 启动崩溃 |
| **PR A 单独** | ✅ | ❌ 上游先崩 | ❌ 上游先崩 |
| **PR C 单独** | ✅ | ✅ **正常**（R38 `07543b9c` 实测）| ⚠️ 正常启动，**语音仍半速** |
| **PR A + C** | ✅ | ✅ 正常（R38 `be23005e` 实测）| ✅ **正常** |

**两个 PR 都不能省。** A 独占修复 `PCSG01124` 的 AAC 半速；C 独占修复两者的启动崩溃，
且是 `PCSG00992` 音频正常的**唯一**必要条件。这也是它们必须分成两个 PR 而不是一个的理由：
任一单独合并都有独立的收益，也都有独立的可验证效果。

### R38 最新验证状态

**C43 `7a823bea`（已随 C44 推入 #4576）** 修掉 #4576 那条 line-380 的评论所指的不对称：释放一个 voice 时，
`release_host_state` 只用宿主地址比较 patch owner，而读侧 `SceNgs.cpp:188/197` 一直在比对 generation。
后果是目的端被释放后留下的 owner 记录（刻意保留，让已排队的音量仍可写入）会匹配 guest
在该地址**后来新建**的 voice；释放这个替换者就会清掉仍然存活的源端路由槽，而
`Voice::patch()` 是先激活槽位、后发布 owner 记录，所以在这个窗口里的释放会拆掉一个
创建时刚刚报告成功的路由。

修复内容：从 `live_voices` 读 `self` 的 generation（在同一个 `host_tables_mutex` 下，安全，
因为三个拆除点都是先 `release_host_state` 后 `unregister_live`），要求
`dest == self && dest_generation == self_generation` 才退役槽位。音量暂存那条路径
（`ngs.cpp:365-369`）不读目的端，因此不受影响。

| 项 | 结果 |
|---|---|
| 增量编译 `ngs.cpp.obj` | ✅ `INCEXIT=0` |
| `clang-format --dry-run --Werror` | ✅ 干净 |
| `patch_lifecycle_test` 第 13 节 | ✅ 7 条断言全过，`0 failure(s)` |
| 全量干净重建 | ✅ `BUILD_EXIT=0` |
| 实机 | ⚠️ 未单独测 C43；C 线 `4592-1ded0f91` 与 A+C `4608-0a95306a` 均已通过 |

**C44 `3565ddeb`（已推 #4576）** 把 C43 留下的 fallback 去掉。C43 在 generation 读不到时退回
按地址比较 —— 而正是「按地址比较」这件事本身，才是 C43 要消灭的匹配错误。既然 `release_host_state()`
在三个拆除点都跑在 `unregister_live()` 之前，读不到 generation 就不该发生；真发生了，与其退回危险
的地址比较，不如**判定不匹配、什么都不做**：owner 记录留在原地，不变量被破坏的后果从「拆掉一条
活着的路由」降级成「留下一条陈旧记录」。

注意这里说的是「陈旧记录」，不是「读侧会拦住」——两者的差别见下方 R39 的订正。

判定依据（三条均写进代码注释，并在模型测试里各有一条断言）：

1. `register_live()` 无条件把 `entry.generation` 设为 `next_voice_generation++`，计数器从 1 起；
2. `Voice::init()` 在**一切可能失败的初始化之前**无条件 `register_live()`（它前面只有 `rack = mama;`），
   且无失败返回；`init_rack()` 在 `new (v) Voice(); v->init(rack);` **之后**才 `constructed_voices++`，
   所以 rollback 循环访问到的 voice 一定登记过；
3. `unregister_live()` 是唯一擦除 `live_voices` 的地方，三个拆除点都是先释放后注销。

第 2 条里那个窄窗口（`init()` 登记之后抛异常 → `constructed_voices` 未加 → 悬挂登记）R39 做了
**逐帧追踪**，不再只靠 `std::set_terminate` 一句话 —— `set_terminate` 只说明异常**抵达** terminate
时的行为，不能证明它**不会**被捕获。实际查询结果：

```
init() → init_rack() → sceNgsRackInit（唯一调用者）→ EXPORT 宏 → make_bridge thunk
       → call_import() → kernel/src/thread.cpp 的 import 分派 → 线程 run 循环
```

这一整条链上**没有一处 `catch`**（`thread.cpp` 全文无 `catch`）。所以异常必然穿出线程体 → `std::terminate`
→ `terminate_handler`（`util/src/logging.cpp:61-78`）记录后 **`std::abort()`**。因此「进程继续运行
但 `constructed_voices` 未增」这个状态不成立，`std::abort()` 之后不存在可用状态。

**这是对当前调用图的静态判断，不是动态观测。** 若将来有人在某个 export 外包一层 catch 并继续执行，
这条推理失效。

**必须说清读侧能防什么、不能防什么**（R39 订正，此前写得过头了）：

`still_live()` 只做两件事——地址是否在 `live_voices` 里、`generation` 是否等于传入值。
`VoiceLiveness` 只有 `generation` 和 `owner` 两个字段，**没有「初始化已完成」标志**。因此：

| 场景 | 读侧能否拒绝 |
|---|---|
| 地址被复用，旧记录还在 `live_voices` | ✅ **能**。generation 不符，返回 false |
| 原地址、原 generation，但 `init()` 未完成（登记后抛异常） | ❌ **不能**。两者都匹配，返回 true |

也就是说 **generation 解决的是地址复用的误认，不是初始化是否成功**。此前那句「悬挂登记即使出现
也会被拒绝」把这两件事混成了一件，是错的。

但当前调用图下这种情况不会出现：`init()` 抛异常 → 无 catch → `std::abort()`，进程不在了，
不存在「继续运行且读侧拿到这个登记」。所以正确表述是——**读侧不是兜底，它只覆盖地址复用；
「未完成初始化」这一种靠调用图排除，而调用图一旦变化就需要额外设计**。

**为什么当前不加 RAII 登记回滚：** 抛异常走到那里时进程已经 `abort`，析构不会执行，加了也不会跑。
将来若引入捕获并继续的路径，那时才需要它——**并且届时 RAII 确实是有用的**：

| catch 的位置 | RAII guard 能否清理 |
|---|---|
| 在 `init()` **之外**（guard 作用域外）| ✅ **能**。异常离开 `init()` 时栈展开会执行 guard，注销在 catch 之前完成 |
| 在 guard 作用域**之内**且未离开该作用域 | ⚠️ 不能。需另设清理逻辑 |

（R39 订正此前「RAII 对未来 catch-and-continue 无效」的说法，那是错的。）

真到了那一天，最干净的做法仍不是加 guard，而是把 `init()` 拆成登记+提交两段式：
`construct` 阶段登记，`commit` 阶段才允许读侧看见。这样「未完成初始化」在读侧天然不可见，
不依赖任何清理是否跑过——比 RAII 更彻底，因为它连「cleanup 之前有个窗口」都不留。

顺带删掉了 `owner.source == nullptr` 那条分支：`register_patch_owner()` 只在两端 `acquire_owner`
都成功时调用，而 `acquire_owner` 对 null 返回 false，所以记录一定有 source。留着它在新语义下
永远不可达（前一个 `continue` 已经跳过），是误导性死代码。

| 项 | 结果 |
|---|---|
| 增量编译 `ngs.cpp.obj` | ✅ `CHK_EXIT=0` |
| `clang-format --dry-run --Werror` | ✅ 干净 |
| `patch_lifecycle_test` 第 14 节 | ✅ 84 条断言全过，`0 failure(s)` |
| 全量干净重建（C 单独） | ✅ `BUILD_EXIT=0`，`4594-07543b9c-erobug/pr-c-ngs` |
| 全量干净重建（A+C 合并） | ✅ `BUILD_EXIT=0`，`4610-be23005e-erobug/r38ac` |
| **实机（C 单独）** | ✅ **用户判定通过**。`PCSG00992` 音频正常 —— **无需 PR A** |
| 实机（A+C 合并） | ✅ 用户判定通过，两个游戏均正常 |

**C44 的实机结论带来一个此前记录不准确的事实修正：`PCSG00992` 只需要 C 就能正常播放 NGS
音频，不需要 A。** 之前把「C 单独时语音半速」当成对所有目标游戏成立，实际上那条观察只属于
`PCSG01124`（它的语音走 AAC，需要 A）；`PCSG00992` 的语音在 NGS 内部解 ATRAC9，不经过 AAC，
所以 C 到位就够了。详见上方「为什么拆成两个 PR」。

这次实测是**两个包都跑了**：C 单独包证明 `PCSG00992` 不依赖 A，A+C 包证明 C44 没有让合并线
退化。C44 改的是释放路径的判定，正常播放不经过它，因此「跑通不崩溃、音频无明显异常」正是它
能给出的最强结论 —— 不变量被破坏才会触发的分支，实机正常播放不会走到。

### 音频路径实测：三个标题，三条不同的路

这一轮给 5 个位置加了临时探针（**只存在于诊断分支 `diag-aac-port`，不在任何补丁里**），
用来回答「某标题的语音为什么没有经过 AAC 探针」。实测日志
`Vita3K_DIAG_AUDIOPATH2`（`4612-b85f193d-erobug/diag-aac-port`，3599 行）。

| | PCSG00786<br>ご注文はうさぎですか | PCSG01183<br>メモリーズオフ | PCSH00054<br>無雙OROCHI 2 |
|---|---|---|---|
| `libngs` 加载 | **否** | 是 | 是 |
| `sceNgsSystemInit` | **0** | 1 | 1 |
| `sceAudiodec` 建解码器 | **13** | **0** | 18 |
| ├ ATRAC9（`0x1003` = 4099） | **12** | 0 | 5 |
| └ AAC（`0x1005` = 4101） | 1 | 0 | 13 |
| 音频端口 | 1 个（len 256） | 1 个（len 512） | 8 个（512 / 1024） |

结论分两层，缺一层就会得出上次那个错误印象：

1. **PCSG00786 的声音主体是 ATRAC9，不是 AAC。** 上一版探针只埋在 `AacDecoderState`，
   所以那 12 次 ATRAC9 解码完全不可见，看起来「探针没触发」。
2. **PCSG01183 连一个 `sceAudiodec` 解码器都不建。** 它加载 `libngs`，语音由 NGS 内部
   `Atrac9Module::decode_more_data` 直接 `make_unique<Atrac9DecoderState>` 解码
   （`vita3k/ngs/src/modules/atrac9.cpp:83`），绕过整个 `sceAudiodec` 导出层。

**唯一在三个标题里都触发的探针是 `sceAudioOutOutput`**（`PROBE audio out`，78 次，全部
`buf=data silent=0`），这验证了「所有音频路径最终汇聚到这一个导出」的假设
（`audio_output()` 在生产代码里只有 `SceAudio.cpp:231` 一处调用）。

对 #4577 AAC 那条 Major 的意义：三个标题、8 个以上音频端口，**全部 `type=0`（MAIN）、
`freq=48000`**，从未出现 `type=2`（VOICE）端口；14 次 AAC 解码全部报 `declared=48000 Hz`。
而 `SceAudio.cpp:162` 又强制 MAIN 必须 48000，`sceAudioOutOutput` 本身不带频率参数。
**「guest 把解码器报告的 24000 当作播放时钟」这个前提，在三个标题里都不成立。**

### R37 最新验证状态

| 包 | 版本串 | 构建 | 实机 |
|---|---|---|---|
| **C 独立（最新）** | `4592-1ded0f91` | ✅ `BUILD_EXIT=0` | ✅ **通过** |
| **A+C（最新）** | `4608-0a95306a` | ✅ `BUILD_EXIT=0` | ✅ **通过** |
| A 独立 | `4565-c501be38` | ✅ `BUILD_EXIT=0` | ⚠️ **无实机记录** |

- 两个通过的包分别对应目标游戏 `PCSG00992`（NGS 音频）与 `PCSG01124`（语音卡顿）。
- **A 独立包只有构建记录，没有实机验证。** A 与 C 文件零交集、符号零互引，但
  **A 单独无法运行目标游戏**（上游在 A 之前就崩溃），所以 A 的构建成功不能推出可玩性。
- 构建成功 ≠ 实机通过。上表分列，不合并表述。
- 逐项证据（构建命令、`BUILD_EXIT`、508 条断言、`clang-format`、整树相等证明）
  见 [`docs/build-summary-r37.md`](docs/build-summary-r37.md)。

**R38 的独立记录见 [`docs/build-summary-r38.md`](docs/build-summary-r38.md)**（C46 提交链、
536 条断言、C43/C44 **无实机验证**）。R37 那份是 C42 轮次的历史记录，数字不覆盖、不合并。

### 历史实机记录（保留，不代表当前最新）

以下为 R37 之前的记录，按时间倒序保留，**不作为 R37 的验证依据**：

**A+C `4614-d72cfe01`**（2026-12-11 实机通过；此前的 `4612-ed130dc0` 同样通过；
此前的 R31 A+C `4601-80623185`、R26 联合包 `F35B1074`、C 单独包 `B112385A` 也均通过）：`PCSG01124` 与
`PCSG00992` 两个目标游戏均运行正常。此前 R19（PR #4576 第二轮复审 13 条修复后）做过 C 单独 10 分钟、
A+C 15 分钟高频触发音效无掉音；R17 的对应结果是 C 单独 `CF38D3F1`、A+C `1149E7FE`。

**仍缺的是 R20 C 单独的回测**（`9014606C`，已编译通过、512 目标、199,891 行、零错误，包已交付）。
它验证的是「C 单独时 `PCSG01124` 语音仍半速」这一已知结论（**不适用于 `PCSG00992`**，后者在
C 单独下音频已正常，见上表），不是回归阻塞项。

**A 单独无法运行目标游戏，这是测试依赖而非代码依赖** —— 两个 PR 的代码完全独立（见 `docs/current-task.md` 的独立性证明）。

---

## 验证状态

**先分清两件事，此前混在一张表里过：**「构建通过」是编译层面的证据，「实机通过」是运行层面的证据。
A 单独**永远无法实机验证**（上游缺测试依赖，见上文），所以它只有构建证据。

### 构建证据（按轮次，只有干净全量构建才算）

| 组合 | R17 | R19 | R20 | R21 | R23 | R24 | R25 | R26 |
|---|---|---|---|---|---|---|---|---|
| PR A 单独 | ✅ `BUILD=0`（512 targets，`5BF0DCDF`）| — | — | ✅ `BUILD=0`（1166 targets，`FA1C6CF9`）| — | — | — | — |
| PR C 单独 | — | ✅ `BUILD=0`（442 targets） | ✅ `BUILD=0`（512 targets，`9014606C`） | ✅ `BUILD=0`（512 targets，`A26C3A96`）| ✅ `BUILD=0`（512 targets，`C3A8B602`）| ✅ `BUILD=0`（512 targets，`B06B6DBE`）| ✅ `BUILD=0`（`A1EA5211`）| ✅ `BUILD=0`（`B112385A`）|
| A+C 联合 | — | ✅ `BUILD=0`（无日志留存） | — | ✅ `BUILD=0`（512 targets，`78349ACD`）| — | ✅ `BUILD=0`（512 targets，`F7CAE969`）| ✅ `BUILD=0`（`3EEC1126`）| ✅ `BUILD=0`（`F35B1074`）|

C 单独的 R24 重建（第三轮审阅的 `patch_bytes` 溢出 + reverb 两处守卫落成 `b412afb1` 之后）：

```
Vita3K v0.2.1 4578-b412afb1-erobug/pr-c-ngs     SHA-256 B06B6DBE
ninja -f build-Release.ninja   [511/512]        199,902 行日志   0 错误   BUILD_EXIT=0
```

同样是一次干净全量重建（先删 `vita3k/**`、`tools/**` 下全部 `.obj`/`.pdb`/`.lib`）。版本计数从
`4577`（R23 的 `C3A8B602`）变成 `4578`，正好对上 R24 新增的那一个提交。

A+C 联合的 R24 重建（`pr-ac-r24` = `32e76225`，A 的 8 提交合入 C 的 28 提交，零文件重叠）：

```
Vita3K v0.2.1 4587-32e76225-erobug/pr-ac-r24    SHA-256 F7CAE969
ninja -f build-Release.ninja   [511/512]        199,900 行日志   0 错误   BUILD_EXIT=0
```

同样干净全量重建。版本计数 `4578 → 4587` = 28 个 C 提交 + 8 个 A 提交 + 1 个合并提交，对得上。
两份产物分别在桌面的 `Vita3K_R24_C_B06B6DBE`（C 单独）与 `Vita3K_R24_AC_F7CAE969`（A+C 联合）。

R26 的两个重建（`voice_count` 乘法改写落成 C30 `e3995235` 之后，联合树 `7ae58f6f`）：

```
Vita3K v0.2.1 4580-e3995235-erobug/pr-c-ngs     SHA-256 B112385A
ninja -f build-Release.ninja   [511/512]        199,902 行日志   0 错误   BUILD_EXIT=0

Vita3K v0.2.1 4591-7ae58f6f-erobug/pr-ac-r24    SHA-256 F35B1074
ninja -f build-Release.ninja   [511/512]        199,900 行日志   0 错误   BUILD_EXIT=0
```

均为干净全量重建。版本计数实测 `pr-c-ngs` 30 提交 → `4580`，`pr-ac-r24` 41 提交（含 3 个 merge）
→ `4591`，差额 `11 = 8（A）+ 3（merge）`。产物在桌面的 `Vita3K_R26_C_B112385A` 与
`Vita3K_R26_AC_F35B1074`，**两组实机均通过**。

C 单独的 R23 重建（第二轮审阅的九处修复落成 `bc3dcce4` 之后）：

```
Vita3K v0.2.1 4577-bc3dcce4-erobug/pr-c-ngs     SHA-256 C3A8B602
ninja -f build-Release.ninja   [511/512]        130,450 行日志   0 错误   BUILD_EXIT=0
```

这一轮**没有跑增量**：R21 的 `A26C3A96` 之后我在同一棵树里做过一次增量，结果 `ninja -n` 的预演输出被我
误读成「无待办」（它实际报的是 `[1/2] Re-running CMake...`，也就是**有**工作），并且在没加载 vcvars 的
环境里跑过一次、以 `fatal error C1083: 无法打开包括文件: "cstdint"` 失败。这类「环境没配好」的失败不会
在树里留下可辨识的痕迹，所以 R23 直接删掉 `vita3k/**` 与 `tools/**` 下的 `.obj`/`.pdb`/`.lib` 做了全量
重建，`BUILD_EXIT=0` 与 `[511/512]` 都来自那次日志。

**顺带修掉了一个一直在丢证据的脚本缺陷：** 旧的 `_fullbuild.bat` 先 `cd /d` 进仓库、再用相对路径写
`%LOG%`，日志因此落到**工作树里**而不是脚本所在目录，并且 `del /s /q` 的逐文件回显把日志前段填满。
R23 的日志改用绝对路径，退出码单独一行 `BUILD_EXIT=` 追加，字段不再依赖重定向的完整性。

A 单独的 R21 重建（**R17 之后第一次重新独立验证这个分支** —— 中间几轮只建了 C 和 A+C）：

```
Vita3K v0.2.1 4557-30056a51-erobug/pr-a-aac     SHA-256 FA1C6CF9
ninja -f build-Release.ninja   [1166/1167]   248,272 行日志   0 错误
```

C 单独的 R21 重建（含 C-6/C-7 两个提交）：

```
Vita3K v0.2.1 4576-d524d5c2-erobug/pr-c-ngs     SHA-256 A26C3A96
ninja -f build-Release.ninja   [511/512]       199,901 行日志   0 错误
```

版本计数从 `4575`（R20 的 `9014606C`）变成 `4576`，正好对上 R21 新增的那一个 C 提交。

A+C 联合（在 `f58ed333` 上按顺序应用 38 个补丁）：

```
Vita3K v0.2.1 4583-ea5708fc-erobug/tmp-ac-r21    SHA-256 78349ACD
ninja -f build-Release.ninja   [511/512]        199,899 行日志   0 错误
```

三个配置的完整凭据（命令、树哈希、清理范围、退出码、target 进度、日志行数与 SHA-256 指纹，以及
每个数字怎么复算）见 [`docs/build-logs/R21_build_summary.txt`](docs/build-logs/R21_build_summary.txt)；R24 / R25 两组构建见 [`docs/build-logs/R24_R25_build_summary.txt`](docs/build-logs/R24_R25_build_summary.txt)；R26 两组（C 单独 `4580` / A+C `4591`）见 [`docs/build-logs/R26_build_summary.txt`](docs/build-logs/R26_build_summary.txt)；
R27 两组（C 单独 `4581` / A+C `4593`）见 [`docs/build-logs/R27_build_summary.txt`](docs/build-logs/R27_build_summary.txt)。
原始日志合计约 79 MB，不入库，所以摘要里给了指纹而不是链接。

**这几个版本号不能互推。** 中间那个数字是 `git rev-list --count` 的结果，数的是从仓库根起的总
提交数（`vita3k/config/src/version.cpp.in` 用 `GIT_COUNT` 填进去），反映的是**各自分支的历史长度**，
不是「上游 + 本次提交数」：A 分支报 `4557`、C 报 `4576`、联合报 `4583`，三者互不相干，做加减法会得到
错误结论。能用加减法核对的只有提交个数 —— A 是 8 个、C 是 28 个，这三个数是真的。

（我第一版这里写成「`4575` 加 7 等于 `4583`，A 单独却是 `4557`，对不上」，是把两个不同量当成同一个了。
记在此处，因为这类「数字看着像能推」的错误在本项目已经出现过。）

**R17 的 A 单独构建是有凭据的，我一度以为没有。** 归档里 `PR_A_build_summary.txt` 记着 199,728 行、
0 错误、`5BF0DCDF`、`[511/512]`、`BUILD=0`，是完整的。我之所以判断错，是因为去看了
`_log_a.txt` —— 那是**另一次失败的尝试**（7,567 行、`[29/30]`、`BUILD_EXIT=-1`、4 个未解析符号，
正是陈旧 `.obj`/`.lib` 残留的典型症状），拿它当 R17 的证据就会得出「A 从未建成」的错误结论。
**日志文件存在 ≠ 它对应你要找的那次构建**，认证据要看日志里的分支、target 总数和退出码。

**注意配置口径：** 这个树是 `Ninja Multi-Config`，`ninja` 裸命令驱动的是 `build.ninja`，在本树里是
**Debug**；R19/R20 的全部历史证据都是 **Release**。必须写 `ninja -f build-Release.ninja`。我这次先误跑了
一次 Debug（542 targets、产出 `bin\Debug\Vita3K.exe`），那份结果与历史证据不可比，已弃用。

### 实机证据

| 组合 | 状态 |
|---|---|
| 纯上游 | ❌ 崩溃 |
| **R28 C 单独** | ✅ **实机通过，用户判定「通过」**（`D59D6218`，`v0.2.1 4581-d0be3775`）。仅注释改动（信任边界措辞），exe 33,349,632 B；包 138 文件，已不再携带 config.yml / gui-configs |
| **R28 A+C 联合** | ✅ **实机通过，用户判定「通过」**（`4E1B0658`，`v0.2.1 4593-a5c5a211`）。A8 四个 codec 修复 + C31 同时进入二进制，exe 33,358,848 B |
| **R27 C 单独** | ✅ **实机通过，用户判定「通过」**（`2063C6B9`，`v0.2.1 4581-8b47e5e6`）。C31 的 `voice_count` 上界、已更正的注释、以及重写的 84 条 boundary 断言；正常路径预期与 R26 逐字节相同 |
| **R27 A+C 联合** | ✅ **实机通过，用户判定「通过」**（`2A092438`，`v0.2.1 4593-04009037`）。A8 四个 codec 修复 + C31（含 A8）同时进入二进制 |
| **R27b C 单独** | ✅ **实机通过，用户判定「通过」**（`81A657FC`，`v0.2.1 4581-9d2113bb`）。同上，仅注释改动，exe 字节尺寸 33,349,632 B 与第一轮相同 |
| **R27b A+C 联合** | ✅ **实机通过，用户判定「通过」**（`D7DAD057`，`v0.2.1 4593-f0deb4b4`）。仅注释改动后重建，字节尺寸与 R27 第一轮完全一致（33,358,848 B） |
| **R26 C 单独** | ✅ **实机通过，用户判定「通过」**（`B112385A`，`v0.2.1 4580-e3995235`）。含 C30 的 `voice_count` 乘法改写；数值由 `boundary_math_test.c` 的 76 个断言钉住（R27 重写为 84 条，并更正了那些常量） |
| **R26 A+C 联合** | ✅ **实机通过，用户判定「通过」**（`F35B1074`，`v0.2.1 4591-7ae58f6f`）。A8 四个 codec 修复与 C29 + C30 同时进入二进制 |
| **R25 C 单独** | ✅ **实机通过，用户判定「通过」**（`A1EA5211`，`v0.2.1 4579-32706a5f`）。含 R25 的 64 位对齐修复，**不含** C30（该包在 C30 之前构建）。当时 `boundary_math_test.c` 为 60 个断言。**注意：这两处缺陷只在 patch 数或 voice 数极端的输入下触发，实机通过说明的是正常路径未被破坏，不是缺陷被游戏验证** |
| **R25 A+C 联合** | ✅ **实机通过，用户判定「通过」**（`3EEC1126`，`v0.2.1 4589-db09594d`）。A8 的四个 codec 修复与 C29 进入二进制；**不含** C30 |
| **R24 C 单独** | ✅ **实机通过，用户判定「通过」**（`B06B6DBE`，2026-12-10 12:29 交付）。覆盖第三轮 `patch_bytes` 与 reverb 两处守卫；数值部分由 `boundary_math_test.c` 当时的 60 个断言钉住（现为 76），实机关注点是延迟线不再因 NaN 每帧重分配 |
| **R24 A+C 联合** | ✅ **实机通过，用户判定「通过」**（`F7CAE969`，2026-12-10 12:44 交付）。这是第三轮两个 C 修复与 A8 四个 codec 修复**第一次同时进入二进制**，把 A+C 证据从 R21（`78349ACD`）推进到含 R22–R24 全部改动的状态 |
| **R23 C 单独** | ✅ **已实机运行（`C3A8B602`，2026-12-10 09:36 交付）**，用户判定「通过」。这是 C 单独第一次覆盖第二轮九处修复；语音半速在此前的 R19 冷测（`AEFEE434`）里已确认改善，本轮未见退化 |
| **R21 A+C 联合** | ✅ **已实机运行（`78349ACD`，2026-12-10 08:32–08:39）**。两个目标游戏均正常：`PCSG01124` 金色のコルダ２ff 59 秒、`PCSG00992` 遙かなる時空の中で３ 5 分 27 秒。全程无崩溃，日志仅 1 条 `[E]`（Discord RPC 未启动，与音频无关） |
| PR C 单独 | ✅ 可运行；10 分钟长测（R19，`AEFEE434`），声音正常、`PCSG01124` 语音半速、效果尾音自然衰减（`PCSG00992` 未在 C 单独下测过，R38 `07543b9c` 补上了：正常）|
| A+C 联合 | ✅ 语音与 BGM 均正常（R19，`9D820F59`，15 分钟高频音效） |
| **R20 C 单独** | ⚠️ 未回测（`9014606C`，包已交用户未测）。R24 的 C 单独 `B06B6DBE` 已通过且覆盖 R20 的全部改动，这个包不必再测，留在这里只是保持交付记录完整 |

### 功能验证

| 项 | 状态 |
|---|---|
| **NGS 生命周期门控覆盖** | ✅ **28 个导出**：19 `NgsVoiceAccess` + 5 `PatchAccess` + 2 `Rack::acquire_owner` + 2 `host_state()`，均在访问 guest 数据前取 owner gate |
| **FFmpeg MP3 输出格式** | ✅ **实测 s16p**（`tests/ffmpeg_probe.c`）|
| **MP3 容量边界** | ✅ 三版本算式边界已测（逻辑测试，非样本解码）|
| **ClearContext 专项** | ✅ **逻辑已测**（`tests/decoder_lock_drain_test.cpp`）—— 锁的递归性、`flush()` 失败向上传播、PartlyDecode 同锁互斥；⚠️ 仍无游戏内触发路径，实机不会走到 |
| **MP3 MPEG-1/2/2.5 真实码流** | ✅ **56 项通过**（`tests/mp3_frame_size_test.cpp`）—— 真实解码器确认 1152/576/576；音频内容为静音 |
| **NGS DSP 复用边界** | ✅ **已测**（`tests/module_pass_test.cpp`）—— biquad 历史仅在进入 ACTIVE 时清零；wet=0 仍保干声且延时线继续推进；`Comb::init` 把 damp 夹在 0.95 |
| **阻尼上限 0.95 的依据** | ✅ **已实测量化**（`probe_pole_corner.c` / `probe_tail_energy.c`）—— 「略小于 1」的转折频率是 0 Hz，等于只通过直流；0.95 是 392 Hz |
| DSP 与硬件一致性 | ⚠️ 未验证（近似实现，无真实硬件可比对）|

### 构建日志凭据

| 构建 | 轮次 | 日志行数 | ninja target 数 | 日志文件 |
|---|---|---:|---:|---|
| PR A 单独 | R17 | 199,728 | 512 | —（未留存）|
| PR C 单独 | R19 | **181,628** | 442 | `_log_c2.txt` |
| A+C 联合 | R19 | 199,892 | 442 | —（未留存）|
| PR C 单独 | R20 | **199,891** | 512 | `_log_c_final.txt` |

**这几行不是同一个版本的统计**，每行都删除了 `vita3k/` 与 `tools/` 下全部 `.obj`/`.pdb`/`.lib` 后重建，
配置相同（`ci-windows-msvc`，Release），但代码本身在不同轮次之间有变化。

**R19 的 C 单独一行已更正：此前的 199,892 没有日志凭据**，R19 的归档目录已不存在；现存唯一能核对的
R19 日志 `_log_c2.txt` 是 181,628 行。A+C 那一行同样没有留存日志，如实标为未留存。
**只有 R20 的 199,891 是当前手上能直接重跑的。**

**关于「日志行数」和「target 数」这两个口径：**

- **日志行数**是整份构建日志的行数，含 MSVC 的 `注意: 包含文件` 展开行。它的用途只有一个：证明这是一次
  从零开始的全量构建，不是增量。
- **target 数**是 ninja 打印的 `[N/M]` 里的 M。R19 是 442，R20 是 512。

**442 与 512 的差异不是统计口径不同，而是两次构建实际求值出的目标图不同。** 依据：R19 日志从
`[1/444]` 起步，中途 ninja 重算过一次目标图（`[1/444]` 与 `[2/444]` 之后出现重算行），最终收敛到
`[441/442]`；R20 日志从 `[1/512]` 一路到底。两次都没有 ninja 报错，目标数差异来自 CMake 对当前
源码状态求值的对象图不同（R20 触及了 `system.h`，重编范围更广）。

**此前 CHANGELOG 记的「442 步」和 README 记的「512 targets」曾经并排出现却不解释，是我造成的混乱** ——
复审提出这一点是对的。现在两者都标了轮次，并说明是目标图差异而非口径差异。

**未验证项一律如实标注，不把静态审查写成实测通过。**

---

## 需要审阅者判断的问题

1. **C2 的锁序方案** —— 选「加锁」而非「全部 accessor 改返回 `shared_ptr`」。理由：后者要动大量调用点，且每采样路径有开销；锁序与现有 teardown 约定一致。
2. **C3 的 guest 对象残留容器** —— `Rack::voices` / `modules`、`Voice::inputs` 仍在 guest 内存。论证是「分配顺序上的未使用」，**不是格式上的不可写**。
3. **DSP 硬件语义** —— `fDryMB` 疑似 millibel，`nLoopEnd` 未知。代码标 `approximate`，未猜转换公式。
4. **A2 的容量契约形式** —— 成员字段 vs `receive()` 显式参数。

详见 `docs/current-task.md` 第九节。

---

## BGM 循环修复（独立于两个 PR）

部分 Vita 游戏 BGM 的 `smpl.loop_end` 距数据末尾不足一个 ATRAC9 superframe（1024 samples），
导致 BGM 只播一遍。**根因在模拟器侧**：`SceAudiodecInfo::bit_rate` 把 bps 当成了 kbps
（#4648）—— 行级修复是 `info.bit_rate = decoder->get(DecoderQuery::BIT_RATE) / 1000;`，
修好后**原始未修改的 `Bgm.dat` 即可正常循环**。资源侧改 `Bgm.dat` 的 `loop_end` 是有效的
规避手段。

- **模拟器侧根因与最终修复（权威）：** [`docs/bgm-loop-fix/EXP4648_AT9_BITRATE_FIX.md`](docs/bgm-loop-fix/EXP4648_AT9_BITRATE_FIX.md)
- **索引与结论：** [`docs/bgm-loop-fix/README.md`](docs/bgm-loop-fix/README.md)
- **资源侧文档：** [`PCSG00921_LOOP_ROOT_CAUSE_FINAL.md`](docs/bgm-loop-fix/PCSG00921_LOOP_ROOT_CAUSE_FINAL.md)（根因）、[`CORRECTION_STUTTER_WAS_PROBE.md`](docs/bgm-loop-fix/CORRECTION_STUTTER_WAS_PROBE.md)（旧卡顿结论撤回）
- **脚本：** [`tools/bgm-loop-fix/`](tools/bgm-loop-fix/)（参数化，默认只读）
- **落地：** `v6-baseline` @ `efdcfb317`（上游 + A + C + loopfix）；补丁 [`patches/fix-loopfix-4648.patch`](patches/fix-loopfix-4648.patch)
- **口径：** 模拟器侧缺陷已定位并实测修复通过（原始 `Bgm.dat` 循环正常）；资源侧规避仍有效；硬件行为未知

PR 审阅不需要看这部分，除非关心音频资源循环语义。

---

## 目录结构

```
.
├── README.md                      本文件
├── docs/
│   ├── CHANGELOG.md               每轮修订记录
│   ├── current-task.md            本次任务完整说明（技术细节、逐项修复、证据）
│   ├── bgm-loop-fix/              BGM 循环修复资料（7 份文档 + 索引 README）
│   └── build-logs/                全量构建摘要（R17 … R38，含日志指纹与复算命令）
├── tools/                         辅助脚本
│   ├── bgm-loop-fix/              BGM 循环修复脚本（参数化，含 README）
│   ├── hardware-ab/               实机 A/B 日志分析
│   ├── cr_timeline.py             CodeRabbit 时间线整理
│   └── verify_c_series.sh         C 系列补丁校验
├── patches/
│   ├── fix-a-aac.patch            PR A 合并补丁（82,723 B）
│   ├── fix-ngs-state-dsp.patch    PR C 合并补丁（257,652 B）
│   └── commits/                   分提交补丁（59 个：A 15 + C 44，供 git am）
├── tests/                         专项测试源码与运行脚本
│   ├── .gitignore                     忽略 runner 编译产物
│   ├── README.md                      测试说明与边界声明
│   ├── ffmpeg_probe.c                 探测程序，不产生断言（--）
│   ├── decoder_lock_drain_test.cpp    解码器锁与排空（24 项）
│   ├── envelope_lifecycle_test.cpp    索引钳制与生命周期（14 项）
│   ├── envelope_release_test.cpp      Envelope release 行为（41 项）
│   ├── envelope_replay_test.cpp       重播后 release 状态（9 项）
│   ├── envelope_segment_test.c        包络分段推进（32 项）
│   ├── lifecycle_order_test.cpp       锁前窗口顺序（17 项）
│   ├── lifecycle_test.cpp             生命周期竞态（14 项）
│   ├── module_pass_test.c             DSP 模块边界（20 项）
│   ├── mp3_frame_size_test.cpp        MP3 三版本真实码流（56 项）
│   ├── patch_lifecycle_test.cpp       Patch 两端与所有权（84 项）
│   ├── probe_pole_corner.c            实测各阻尼系数的低通转折（探测，无断言）
│   ├── probe_tail_energy.c            实测各阻尼上限的尾音能量（探测，无断言）
│   ├── rack_addressing_test.cpp       Rack 基址对齐与 Voice 键（11 项）
│   ├── rack_release_wait_test.cpp     RackRelease 等待交错（12 项）
│   ├── scheduler_release_test.c       scheduler 层 release 归属（51 项）
│   └── run-*.bat                      每个测试一个 runner（19 个，其中 1 个是负向对照）
└── .gitattributes                 固定 LF，使补丁哈希在任何检出下一致
```

---

## 上游基线

| 项 | 值 |
|---|---|
| 仓库 | `https://github.com/Vita3K/Vita3K` |
| 基线 commit | `f58ed333` — `kernel: give a thread create that runs out of memory the allocation's error` |
| 补丁基于 | 该 commit 的 `master` |

**基线的历史：** `418c5bb0` → `7babe8b2` → `f58ed333`。两个分支在 2026-12-09 15:17 一并
rebase 到 `f58ed333`（A 在 15:17:22、C 在 15:17:33），此后上游没有再前进。

**对齐是实测验证过的，不是按 reflog 推断的：** 在 `f58ed333` 上开干净 worktree 重放补丁，两棵树的
哈希与各自分支**逐位相同** —— A 重放得 `e3a7c091`、C 重放得 `6739529a`，与 `pr-a-aac` / `pr-c-ngs`
的 tree 完全一致。A+C 联合应用 33 个补丁也无冲突，且「先 A 后 C」与「先 C 后 A」得到同一棵树
`12fb3c33`，说明两个 PR 的改动互不干扰。

---

## 许可

补丁部分与 Vita3K 一致（GPL-2.0-or-later）。文档部分 CC-BY-4.0。