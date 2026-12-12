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
