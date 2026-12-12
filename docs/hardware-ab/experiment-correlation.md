# 关联验证：AAC 输出缓冲区 ↔ NGS 输入缓冲区

目标：把上一轮的「相隔 2 ms、数值相同」升级为「确实是同一条音频链」。

## 一、上一轮为什么不够

| 缺口 | 后果 |
|:--|:--|
| NGS 日志没有 voice 身份 | 不知道是哪一路 voice |
| 两端都没记 buffer 地址 | 无法证明是同一块内存 |
| 没有记录 PCM 内容 | 无法证明中间没被改写 |
| `on_param_change` 只在参数变化时触发 | 日志行数被误当成 voice 数 |

## 二、本轮加了什么

| 探针 | 触发时机 | 字段 |
|:--|:--|:--|
| `AAC out:` | **每次 Decode 调用退出**（析构函数，任何 return 都不会漏） | `handle`、`ctrl`、`pcm`（guest 地址）、`bytes`、`frames`、`hash` |
| `NGS src:` | **每个源 buffer 开始时** | `voice`、`buf`（guest 地址）、`bytes`、`freq`、`scalar`、`ch`、`sys`、`hash` |
| `NGS consumed:` | **每个 buffer 播完时** | `voice`、`buf_index`、`consumed_bytes`、`decoded_frames` |

`hash` 是 FNV-1a，两端都取**同一偏移处的前 512 字节** —— 取不同跨度会让两个数永远对不上。

## 三、怎么判

先取出全部三类行：

```bash
grep "AAC out:" vita3k.log
grep "NGS src:" vita3k.log
grep "NGS consumed:" vita3k.log
```

然后看 `AAC out` 的 `pcm=` 与 `NGS src` 的 `buf=`：

| 地址 | hash | 结论 | 表述 |
|:--|:--|:--|:--|
| **相同** | 必然相同 | guest 把我们写的缓冲区**直接**交给了 NGS | 「确实是同一条音频链，无复制」 |
| 不同 | **相同** | 中间发生了复制，但内容一致 | 「同一条数据链，经一次复制」 |
| 不同 | 不同 | 见 3.1 | 不能下结论 |

### 3.1 地址与 hash 都不同时

三种可能，需要区分：

1. **NGS 从环形缓冲区的某个偏移开始读**，而我们只哈希了固定偏移 —— 这是本方探针的局限，
   不代表数据不同；
2. 中间经过了**混音/音量调整**，内容被改；
3. 根本是两段不同的音频（比如 NGS 播的是 BGM，AAC 解的是语音）。

判据：看 `NGS consumed: consumed_bytes` 与 `AAC out: bytes` 的量级是否吻合；
再看 `NGS src: freq` 与解码器的实际上报速率是否一致。若两者都吻合而 hash 不同，
最可能是第 1 种（偏移问题），应记录为「探针局限」而不是「数据不同」。

## 四、跑法

只跑 **PCSH00054（無雙OROCHI 蛇魔２）**，进到上次那段（08:30:30 附近对应的剧情），
让对白播几秒即可。日志级别 Trace。

因为日志每次启动会截断，跑完请**把 `vita3k.log` 改名**（例如 `corr-run1.log`）再退出。

## 五、这轮能确认什么

- **确认**：AAC 输出与 NGS 输入是不是同一块内存 / 同一份内容；
- **确认**：voice 身份，从此日志行数与 voice 数量不再混淆；
- **不能确认**：guest 如何得知 32 kHz（那是 guest 内部逻辑，仍不可见）。

即使地址相同，也只是证明「同一条链」，不证明「guest 是从解码器查询得到这个速率」。

---

## 六、构建交付

| 项 | 值 |
|:--|:--|
| 分支 / 提交 | `diag-correlate` / `5156fe46` |
| 基线 | `ab-base`（直通 + AAC receive 诊断 + NGS 时钟探针的前置） |
| 构建目录 | `build/diag-correlate`（独立全新配置） |
| exe 大小 | 33,368,576 B |
| **exe SHA-256** | `4edfd5dd06b5b6e48c328419ed4273908c88933e035b177f45783527e1c4cc01` |
| 打包位置 | `C:\Users\28940\Desktop\Vita3K_AB\DIAG_CORRELATE` |
| 退出码 / 编译错误 | 0 / 0 |
| 探针编入校验 | `AAC out:` ✅ / `NGS src:` ✅ / `NGS consumed:` ✅ |

诊断补丁留档：`patches/experimental/diag-correlation.patch`。

**跑完请把 `vita3k.log` 改名**（日志每次启动会截断）。
