# 加测：NGS 侧的时钟与声明速率

对应 `clock-determination.md` 第九节第 3 条 —— 那份文档里最实质的缺口：

> NGS 直接以声明速率消费 AAC PCM 的标题从未被 instrument。
> 下一个该加的探针是 NGS 波形速率声明。

本轮补上这个探针。

## 一、加了什么

构建分支 `diag-ngs-rate`，基于直通基线（`ab-base`），**只加日志，不改行为**。
三处：

| 位置 | 记录内容 | 用途 |
|:--|:--|:--|
| `init_system`（`ngs.cpp`） | `NGS sys: sample_rate=… max_racks=… max_voices=… granularity=…` | **NGS 的输出时钟**。此前 NGS 侧完全没有可观测量 |
| `PlayerModule::on_param_change`（`player.cpp`） | `NGS player: declared_freq=… scalar=… channels=… type=… sys_rate=… resample=…` | **guest 声明的源速率**与 NGS 混音速率是否一致 |
| AT9 重采样分支（`atrac9.cpp`） | 原有「请求播放速率缩放」的日志，改为每次都打印 `freq / scalar / sys_rate` | 实际发生重采样时的两端速率 |

`resample` 字段就是那个判据：`1` 表示 guest 声明的速率与 NGS 混音速率不同，NGS 会做重采样
—— 这是目前唯一还没被排除的「采样率不匹配变成错误速度」的路径。

## 二、跑哪些标题

按信息量排序：

| 标题 | 为什么跑 | 预期 |
|:--|:--|:--|
| **PCSG01183 メモリーズオフ** | **纯 NGS**：第二轮日志里它有 NGS 初始化、但**没有任何 AAC 解码器** | 最能暴露 NGS 内部的速率关系 |
| **PCSH00054 無雙OROCHI 蛇魔２** | 混合：13 个 AAC 解码器 + NGS + 8 个输出端口 | 检查 AAC PCM 是否被投喂 NGS |
| **PCSG01124 金色のコルダ２ff** | 已确认听感正常的参照组 | 若它也没有 `resample=1`，说明现有结论自洽 |

三个都跑最好；只跑一个的话选 **PCSG01183**。

## 三、怎么判定

### 3.1 先确认 NGS 时钟

```bash
grep "NGS sys:" vita3k.log
```

期望看到 `sample_rate=48000`。如果出现 44100 或其他值，那是新信息，需要单独记录。

### 3.2 核心：有没有 resample=1

```bash
grep "NGS player:" vita3k.log
```

分三种情况：

| 观测 | 含义 | 对结论的影响 |
|:--|:--|:--|
| 全部 `resample=0`，`declared_freq=48000` | guest 给 NGS 的 PCM 就是 48 kHz | **缺口关闭**：没有任何标题让 NGS 做速率转换 |
| 出现 `resample=1`，`declared_freq=16000/24000` | guest 声明了低速率，NGS 会重采样到 48 kHz | **这是关键样本**：如果此时听感正常，说明 NGS 的重采样是正确的，直通仍安全；如果听感异常，就是真正的问题 |
| 完全没有 `NGS player:` 行 | 该标题不通过 PlayerModule 播放（可能只用 AT9 模块） | 记录，换 PCSH00054 再看 |

### 3.3 AT9 路径

```bash
grep "playback rate scaling" vita3k.log
```

出现即表示 AT9 播放速率与 NGS 系统速率不同、走了重采样。记录 `freq / sys_rate`。

## 四、需要同时记录听感

光看日志不够：`resample=1` 本身不是缺陷，关键是**重采样后的速度对不对**。

所以每个标题请同时记录：
- 是否正常速度
- 有无爆音 / 卡顿（AT9 那条日志的原文就警告 "Audio might crackle"）
- 若有异常，出现在哪一句

## 五、边界

- 本轮探针**只回答「有没有发生 NGS 速率转换」**，不回答「转换对不对」——后者要靠听感。
- 探针记录的是**参数变化时刻**的声明值。如果 guest 播放中途改速率，会再打一条。
- 仍不覆盖「解码器速率低于声明速率」的语料缺口（现有语料里没有这种样本）。
- 这是诊断构建，不属于任何 PR。

---

## 六、构建交付

| 项 | 值 |
|:--|:--|
| 分支 / 提交 | `diag-ngs-rate` / `2e6143af` |
| 基线 | `ab-base`（直通，含 AAC `receive` 诊断）|
| 构建目录 | `build/diag-ngs-rate`（独立全新配置）|
| exe 大小 | 33,367,552 B |
| **exe SHA-256** | `7aed04ada4daf84ee8e074b8a8105f856894db53bd79f6f00bd538e2c90a8cd3` |
| 打包位置 | `C:\Users\28940\Desktop\Vita3K_AB\DIAG_NGS_RATE` |
| 构建退出码 / 编译错误 | 0 / 0 |
| 探针编入校验 | `NGS sys:` ✅ / `NGS player:` ✅ / `playback rate scaling` ✅ |

启动前核对 exe 的 SHA-256。

诊断补丁留档：`patches/experimental/diag-ngs-clock.patch`。

## 七、跑完怎么给我

把 `vita3k.log` 放进 `Vita3K_AB\DIAG_NGS_RATE\` 目录，或直接告诉我标题和听感即可。
我会按上面的判定表提取 `NGS sys:` / `NGS player:` / `playback rate scaling` 三类行，
并与该标题的 AAC 流配置对齐。

---

## 八、第一次运行结果：PCSG01124（参照组）

构建 `4616-2e6143af`，日志 `logs/diag-ngs-PCSG01124.log`。
用户操作说明：本次切换语音较快。

### 8.1 NGS 时钟

```
NGS sys: sample_rate=48000 max_racks=5 max_voices=69 granularity=512.
```

**NGS 混音时钟 = 48000 Hz**，与输出端口一致。

### 8.2 声明速率没有差异

```
NGS player: declared_freq=48000 scalar=1 channels=2 type=0 sys_rate=48000 resample=0.
NGS player: declared_freq=48000 scalar=1 channels=2 type=0 sys_rate=48000 resample=0.
```

guest 向 NGS 声明的是 **48000 Hz**，与 `sys_rate` 相同，`resample=0` —— **没有触发速率转换**。
`playback rate scaling` 出现 **0** 次，AT9 路径也没有重采样。

### 8.3 但这个标题几乎不用 NGS

| 调用 | 次数 |
|:--|--:|
| `sceNgsVoiceInit` | **1** |
| `set_default_preset` | 1 |
| `PlayerModule::on_param_change` | **2** |
| `sceNgsRackInit` / `sceNgsVoicePlay` | 0 |

同期有 **16 条 AAC 流、891 次解码**。也就是说 PCSG01124 的对白走的是 AAC 解码路径，
**NGS 初始化了但几乎不参与播放**。因此：

- 本轮证实了「该标题的 NGS 侧没有速率转换」；
- 但**没有**回答「NGS 会不会以声明速率消费 PCM」这个原问题，因为这个标题根本没有这种消费。

**缺口仍然敞着，需要 PCSG01183（纯 NGS、无 AAC 解码器）来回答。**

### 8.4 AAC 侧仍然正常

- 16 条流全部 `声明 24000 Hz / 1 ch → 解码器 48000 Hz / 2 ch, 2048 样本/帧`
- 891 条 `receive` **全部 `delay=0`、`drainable=0`**，`produced=frames=2048` → 直通
- 无 `resample failed`、无 `without a usable resampler`
- 16 段会话，帧率 25.1–39.9，中位 28.0

### 8.5 关于帧率偏高

本轮中位 28.0 帧/秒，比期望的 23.44 高约 19%，比第三轮同标题的 24.4–24.6 也偏高。
原因是本次切换语音较快，片段短，而解码会**提前于播放**：

| 片段时长 | 帧率 |
|--:|--:|
| 0.5–1.0 s | 31–40 |
| 1.2–1.9 s | 27–30 |
| 3.0–4.5 s | 25–26 |

片段越短，固定开销与解码提前占比越大。**离半速值 11.7 仍有很大距离**，结论不变：
不是半速、没有卡死。但短片段不适合用来精确测帧率，长片段更可靠。

### 8.6 探针的一个盲点

`NGS player:` 只在 `playback_frequency` / `playback_scalar` **发生变化**时打印。
如果某个标题对多个 voice 复用同一组参数，就只会打印很少几行。
本轮只有 2 行正是这个原因。

若 PCSG01183 也只打出很少几行，需要再加一个「voice 启动时打印一次」的探针。

---

## 九、第二次运行结果：PCSG01183（纯 NGS 组）

构建 `4616-2e6143af`，日志 `logs/diag-ngs-PCSG01183.log`，会话 08:26:39 – 08:28:08（89 秒）。

### 9.1 结果：`NGS player:` 零行，但不是探针坏了

```
NGS sys: sample_rate=48000 max_racks=17 max_voices=17 granularity=512.
```

NGS 系统确实初始化了，时钟仍是 **48000 Hz**、17 racks / 17 voices。
但该会话中 **NGS 导出调用全部为 0**：

| 调用 | 次数 |
|:--|--:|
| `sceNgsVoiceInit` | **0** |
| `sceNgsRackInit` | 0 |
| `sceNgsVoicePlay` | 0 |
| `set_default_preset` | 0 |
| `PlayerModule::on_param_change` | 0 |
| `sceAudiodec` 解码器 | 0 |

`on_param_change` 只在该模块被真正驱动时触发。**没有创建 voice，就没有声明速率可记**，
所以 `NGS player:` 为 0 是正确结果，不是探针失效。

### 9.2 游戏自己在说 NGS 没数据

TTY 输出里反复出现：

```
*** TTY: ngs end of data.      ×11
*** TTY: mgs::Audio::Initialize()
```

游戏初始化了音频子系统、初始化了 NGS，然后 11 次报告「ngs 数据结束」，但从未创建 voice。

**更正：这不是缺陷。** 用户实听确认该标题**声音完全正确**。
我最初把这条 TTY 推断成「NGS HLE 缺口」是错的 —— 既然没有任何 NGS voice、
也没有 AAC 解码器，而声音正常，说明该标题的音频根本不经过这两条解码路径，
`ngs end of data` 只是游戏自己某个音频流管理器的正常汇报。
保留这一条是为了记录这个误判及其更正，避免以后有人再把它当成缺陷。

### 9.3 对照第二轮同一标题

第二轮（`4612-b85f193d`）该标题的记录与此一致：

| 项 | 第二轮观测 |
|:--|:--|
| `sceNgsVoiceInit` | 0 |
| `sceAudiodec` | 0 |
| `AudioOutOutput` | 13 次探针，port 1, **len=512, freq=48000**, silent=0 |
| `create_decoder` | 0 |
| `ngs end of data` | 13 次 |

该标题的音频**直接由 guest 提交到 sceAudioOut**，端口仍开在 48 kHz。
所以它的输出时钟依然是 48 kHz，只是完全绕过了 AAC 与 NGS 的解码路径。

**听感：正常、完全正确**（用户确认）。既然该标题在没有任何解码器参与的情况下
也能以 48 kHz 正确播放（提交到 48 kHz 端口且听感正常）—— 与「输出端口就是时钟」
这一结论一致。

### 9.4 对缺口的实际影响

原缺口是「NGS 直接以声明速率消费 PCM」。两轮跑下来：

| 标题 | NGS 是否创建 voice | 声明速率 | `resample` |
|:--|:--|:--|:--|
| PCSG01124 | **1 个** | 48000 | **0** |
| PCSH00054 | 未 instrument（第二轮有 `sceNgsSystemInit`） | — | — |
| PCSG01183 | **0 个** | — | — |

结论更新为：**在能够观测到的 NGS voice 上，从未出现过声明速率与 NGS 时钟不一致的情况**
（目前样本量 = 1 个 voice）。缺口从「完全未 instrument」变成「已 instrument，但样本极少」。

补充一条正面结果：PCSG01183 **听感完全正常**。它不走 AAC、不走 NGS，
由 guest 直接以 48 kHz 提交 PCM —— 这为「48 kHz 输出时钟」再添一个独立标题的证据，
但**不**能用于回答 NGS 声明速率的问题。

要真正把它压实，需要一个**会创建多个 NGS voice、且以 PCM 为音源**的标题。
现有语料里没有已确认的样本；PCSH00054 是混合路径，值得用本构建再跑一次看它是否创建 voice。

---

## 十、第三次运行：三个标题，抓到了 `resample=1`

日志 `logs/diag-ngs-3titles.log`（446,044 B，SHA-256 `7ec1fbdc…138c1f`），
一次会话内连续启动三个标题：

| # | 标题 | 开始 | 结束 | 时长 |
|--:|:--|:--|:--|--:|
| 1 | 無雙OROCHI 蛇魔２ Ultimate (PCSH00054) | 08:30:05 | 08:31:26 | 81 s |
| 2 | ご注文はうさぎですか (PCSG00786) | 08:31:37 | 08:32:22 | 45 s |
| 3 | NET HIGH (PCSG00656) | 08:32:31 | 08:33:01 | 30 s |

（日志每次启动会截断重写，所以前两轮单标题的日志已被覆盖；这一份之所以保留三个，
是因为它们是同一次会话里连续启动的。）

### 10.1 三个标题的 NGS 时钟都是 48000

```
08:30:05.502  NGS sys: sample_rate=48000 max_racks=9  max_voices=143 granularity=512.   ← OROCHI
08:32:31.764  NGS sys: sample_rate=48000 max_racks=43 max_voices=74  granularity=256.   ← NET HIGH
```

PCSG00786 没有 NGS 初始化记录。

### 10.2 关键：出现了声明 32000、`resample=1`

```
08:30:30.369  NGS player: declared_freq=32000 scalar=1 channels=2 type=0 sys_rate=48000 resample=1.
08:30:30.371  AAC stream: declared 16000 Hz / 1 ch, decoder reports 32000 Hz / 2 ch, 2048 samples/frame.
```

两条记录数值相同。**但毫秒级的时间相邻不能当证据** —— NGS 调度刻度是 512/48000 ≈ 10.67 ms，探针只落在节拍边界上，1–2 拍的间隔与「无关事件」无法区分。解读：

1. 游戏在这个标题里向 AAC 解码器声明 **16000 Hz**（它的容器里就是这么写的）；
2. 解码器因为 SBR 上报 **32000 Hz**、每帧 2048 样本；
3. 同一次播放中，游戏把 PCM 交给 NGS 时声明的是 **32000 Hz**；
4. NGS 因此做 **32000 → 48000** 的重采样（`resample=1`）。

在 PCSH00054 的这段测试中，guest 向 NGS 声明的 PCM 输入速率为 32 kHz，与 AAC SBR decoder 实际输出的 32 kHz 一致。NGS 随后将其重采样至 48 kHz，实际听感正常。两者的关联有很强的时间与参数证据，但尚未直接追踪到同一 PCM 数据缓冲区。

也就是说：直通交付的 2048 样本/帧（32000 Hz 内容）与 guest 向 NGS 声明的 32000 自洽，
重采样后听感正常 —— 本轮要观察的「声明速率会不会与时钟不一致」已经观察到了，
而且这次不一致被 NGS 正确处理。

**但这不等于证明了 guest 的信息来源。** 两个数值相同是参数层面的旁证，
本轮没有追踪同一条 PCM 缓冲区，也没有记录解码器的速率查询调用，所以「guest 是查询了
解码器才这样声明」仍是未证实的推断，不应写进结论。

同一标题的另外两条 NGS player 记录 `declared_freq=48000 resample=0`（08:30:16 的 48000 内容、
以及 NET HIGH 的 08:32:39），也都是「声明值 = 实际内容速率」。

### 10.3 AT9 的 `playback rate scaling` 是另一回事

`playback rate scaling` 出现 28 次，但看一下数值：

| 项 | 观测 |
|:--|:--|
| `freq` | 全部 **48000**，等于 `sys_rate` |
| `scalar` | 0.9952 – 1.0056（±0.5%）|

也就是说这些不是速率不匹配，而是游戏在做**轻微的播放速率/音高调整**（ADX2 的正常功能）。
`atrac9.cpp` 只要 `scalar != 1` 就会建重采样器，所以触发了那条警告。
它与 AAC、与直通、与本次时钟判定都无关，**不要混进结论**。

### 10.4 缺口状态

| 标题 | `on_param_change` 次数 | 声明速率 | resample |
|:--|:--|:--|:--|
| PCSG01124 | 2 | 48000 | 0 |
| PCSG01183 | 0（未创建 voice）| — | — |
| **PCSH00054** | **2** | **48000 / 32000** | **0 / 1** |
| PCSG00656 | 1 | 48000 | 0 |

**注意：这里是「参数变化事件数」，不是 voice 数量。** `on_param_change` 只在播放参数变化时触发，
复用同一组参数的 voice 不会各打一条。第二轮统计「voice 数」时误把行数当成了 voice 数，
已在此更正。

**缺口已补上观测**（但样本只有 1 个）：NGS 侧的速率转换已经被观察到，
转换的声明值与解码器的实际输出速率相同，且听感正常。

**听感确认：無雙OROCHI（PCSH00054）该段声音完全正常**（用户确认）。
这就是最后缺的一项 —— 日志证明声明值正确，听感证明 NGS 的 32000→48000 重采样结果正确。

两者合起来，NGS 这条路径上能确认的是（**仅此一例**，见 `clock-determination.md` 6.4）：

```
游戏向 AAC 声明 16000
      ↓ SBR
解码器上报 32000、每帧 2048 样本
      ↓
guest 向 NGS 声明 32000（与上者数值相同，来源未追踪）
      ↓
NGS 重采样到 48000（resample=1）
      ↓ 听感
正常
```

「guest 从哪里得到 32000」这一步仍然是空白，见 10.2 的说明。
