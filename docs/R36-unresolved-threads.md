# 未解决 inline discussion 整体复核 —— R36

`gh` 未安装，REST API 不暴露 thread 的 resolved 状态，所以用 GraphQL 直接读 `reviewThreads`：

```
POST https://api.github.com/graphql
{ repository(owner:"Vita3K", name:"Vita3K") { pullRequest(number:N) {
    reviewThreads(first:100) { nodes { id isResolved isOutdated path line
        comments(first:1) { nodes { body } } } } } } }
```

## 结论

9 条 unresolved：**8 条已经修好**（只是没人点 Resolve），**1 条性质是 upstream 未定行为**（#4577 的 Major，已在本仓库 CHANGELOG 记为未决）。

| PR | thread | 位置 | 过期 | 判定 |
|---|---|---|---|---|
| #4577 | `l-xM7CFFe3` | `aac.cpp:281` | 否 | **已修** `aac.cpp:283-291` |
| #4577 | `l-xM7Cuv6L` | `SceAudiodecUser.cpp:521` | 否 | **已修** `mp3.cpp` send 消费前拒绝 |
| #4577 | `l-xM7C09UM` | `aac.cpp:100` | 是 | **未决**（上游行为无证据） |
| #4576 | `l-xM7Bn8_z` | `ngs.cpp:335` | 是 | **已修** `ngs.cpp:356-395` |
| #4576 | `l-xM7B5oLl` | `scheduler.cpp:225` | 是 | **已修** `can_handle_release()` |
| #4576 | `l-xM7CFLQR` | `ngs.cpp:379` | 是 | **已修** owner 保留两端 |
| #4576 | `l-xM7CFLQX` | `ngs.cpp:901` | 是 | **已修** `uint64_t` + 溢出返回 0 |
| #4576 | `l-xM7CFLQn` | `scheduler.cpp:265` | 是 | **已修** `deque_insert` 去重 |
| #4576 | `l-xM7CU0iT` | `envelope.cpp:339` | 是 | **已修** `int64_t total_ms` |

`isOutdated` 只表示行号漂移，不表示已修——6 条标着 outdated 的 C 线问题其实都已经改了，只是线程没人关。

## 逐条证据

### #4577 `l-xM7CFFe3` — has_drainable_output 在 resampler 损坏时会误报

`aac.cpp:283-291` 已经是所请求的形状：`resampler_broken` 时先返回 false，注释写明这样下一次调用才会落到 `send()`，从而把失败暴露出来。

### #4577 `l-xM7Cuv6L` — send 内通道变化会让 MP3 句柄卡死

所建议的做法（消费前比对包自己的通道模式、不匹配就不消费）在 `mp3.cpp` 的 `send()` 里：`get_mp3_packet_channels()` 解析后 `packet_channels > declared_channels` 直接 `return false`，位置在 `avcodec_send_packet()` 之前。同处还有 `header_samples > max_frame_samples` 的帧长拒绝，即"保留解码尺寸检查作为兜底"。

### #4577 `l-xM7C09UM` — HE-AAC 半速（Major）

`isOutdated=true`，指的是被我回退掉的那版代码。这条**不能算修好**：实测直通正常、降采样静音，但"guest 是否使用声明速率"没有证据。已在 `docs/CHANGELOG.md` 记为未决，并撤回了我自己编的"升采样翻倍"解释（实际是 48000→24000 降采样）。

### #4576 `l-xM7Bn8_z` — 目的端释放后源槽未退休

`ngs.cpp:356-395`：在擦除 owner 记录**之前**把 `retired->output_sub_index = -1`，即所要求的"先标记源槽 inactive 再删记录"。同时保留 dest/source 两端（否则音量 setter 会误报 INVALID_HANDLE），安全性由 `PatchAccess` 在 scheduler mutex 下重新校验保证。

### #4576 `l-xM7B5oLl` — 未完成的释放 ramp 应继续排队

新增 `can_handle_release()`（`system.h:270` 基类返回 true，`envelope.cpp:53` 重写）回答的是"这一趟能不能推进 ramp"，与"ramp 是否完成"分开。`scheduler.cpp:302-305` 用它置 `release_owned`，只有 `!release_owned` 才走停止分支，所以 100 ms 释放不会在第一个 block 后被判死。

### #4576 `l-xM7CFLQR` — 退休后音量暂存

`ngs.cpp:376-395` 明确保留 owner 的 source/dest，理由写在注释里：清空会让 `acquire_patch_owner()` 未命中，导致"移除 A→B、B 仍活、设置音量、再 route A→C"这条路径的暂存被静默丢弃。

### #4576 `l-xM7CFLQX` — rack size 溢出

`ngs.cpp:960-995`：`total` 为 `uint64_t`；乘法前用 `voice_count > (UINT32_MAX - 8) / per_voice` 拦截，`patch_bytes` 走 `align3_wide`；最终 `total > UINT32_MAX - 8` 时 **`return 0`**，导出层转成 `SCE_NGS_ERROR_PARAM_OUT_OF_RANGE`，而不是回一个更小的尺寸或钳到 UINT32_MAX。

### #4576 `l-xM7CFLQn` — 重复入队

`deque_insert()` 开头就是所建议的那行：`if (std::ranges::find(queue, voice) != queue.end()) return;`。

### #4576 `l-xM7CU0iT` — 释放时长无符号范围

`envelope.h:116` 的 `release_last_total_ms` 与 `envelope.cpp:381-383` 的 `total_ms`/`previous_ms` 都是 `int64_t`，`static_cast<int64_t>(params->uReleaseMsecs)` 保留 0x80000000 的完整范围与 `-1` 哨兵。

## 处理方式与结果

8 条已修的线各回一条带证据的说明并 resolve；#4577 的 Major 保留 open，因为它的前提（guest 按声明速率播放）至今没有证据，回一句"已修"是不诚实的。

```
#4577  总 21  未解决 1   （只剩 aac.cpp 那条 Major，有意保留）
#4576  总 40  未解决 0
```

回复编号：#4576 r4888289602 / r4888290254 / r4888290972 / r4888291629 / r4888292232 / r4888292882；
#4577 r4888293500 / r4888294081 / r4888294700。

REST API 不暴露 thread 的 resolved 状态，`gh` 未安装，所以全程用 GraphQL：
`resolveReviewThread` 需要 thread 的 node id（`PRRT_...`），`addPullRequestReviewThreadReply` 用它作
`pullRequestReviewThreadId`。这两个动作都不能用普通的 issue comment 接口替代。
