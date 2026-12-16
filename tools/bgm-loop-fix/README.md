# BGM 循环修复工具脚本

本目录是 [`docs/bgm-loop-fix/`](../../docs/bgm-loop-fix/) 中修复脚本的**参数化版本**：
去掉了写死的本机路径，统一用 `argparse` 与环境变量，默认只读或只写输出副本，除
`loopfix_five_games.py --apply` 外不会修改游戏目录。

规则与证据见 [`docs/bgm-loop-fix/README.md`](../../docs/bgm-loop-fix/README.md)。

```
margin = (data_size // block_align) * 1024 - loop_end
margin >= 1024 -> 循环；margin < 1024 -> 播一遍后停止
修复：margin < 1024 时 loop_end = (loop_end // 1024) * 1024（= cap - 1024）
```

依赖：Python 3（仅标准库）。所有脚本都在 Windows 上以 MSYS bash 或 PowerShell 实测运行。

## 默认路径

`--ux0` 默认 `%VITA3K_UX0%`，否则 `%APPDATA%\Vita3K\Vita3K\ux0\app`。所有脚本都可以显式
传 `--ux0` / `--bgm` / `--src` / `--info`，不依赖固定用户名或 AppData。

PCSG00921 / PCSG01157 的脚本默认优先取未修改的原始文件（`Bgm.dat.orig`，其次
`Bgm.dat.backup` / `.BACKUP`，最后才是 `Bgm.dat`），避免对已修复文件再跑一遍。

## 脚本对照与用法

| 脚本 | 原脚本（`BGM-LoopFix/scripts/`） | 作用 | 修改游戏文件 |
|---|---|---|---|
| `loopfix_five_games.py` | 同名 | 五作一键修复 / 回退 | **是**（仅 `--apply`） |
| `p1157_scan2.py` | `p1157_scan2.py` | PCSG01157 全曲目扫描审计 | 否 |
| `p1157_fix.py` | `p1157_fix.py` | PCSG01157 生成修复副本 | 否（写 `--out`） |
| `bgm_align_loops.py` | `bgm_align_loops.py` | PCSG00921 生成修复副本 | 否（写 `--out`） |
| `bgm_margin_audit.py` | `bgm_margin_audit.py` | PCSG00921 全曲余量审计 | 否 |
| `bgm_fmt_verify.py` | `bgm_fmt_verify.py` | PCSG00921 格式与采样数校验 | 否 |
| `verify_five_patches.py` | `verify_five_patches.py` | 五作独立验证（逐字节对比） | 否 |
| `verify_model_five.py` | `verify_model_five.py` | 五作模型验证 | 否 |

相对原脚本的修正：

- `p1157_scan2.py` / `bgm_margin_audit.py` 的判定改为 `margin < 1024`，不再用
  「`loop_end % 1024` 是否对齐」；`bgm_margin_audit.py` 的 `block_align` 从每首 `fmt `
  读取，不再假设 448。
- `bgm_align_loops.py` 去掉「帧边界对齐」的旧说明，按 margin 规则修改。
- `p1157_fix.py` / `bgm_align_loops.py` 的差异检查改为校验「所有差异字节都落在本次修改的
  `loop_end` 字段内」（原版是恒真条件）。
- `p1157_scan2.py` 的 JSON 输出改为可选 `--json`。
- `verify_five_patches.py` 支持 `Bgm.dat.orig` 缺失时回退到 `Bgm.dat.backup` / `.BACKUP`。
- 未收录 `gen_5games_docs.py`（写死本机路径并会重写两份文档）与 `deploy_patches.py`
  （会覆盖游戏目录文件且无 dry-run）；因此五作逐曲明细文档的开头不再写「由脚本生成」，
  改为「对比修复前后文件逐曲实测」。

### 常用命令

```powershell
# 五作：先 dry-run，再应用（--out 为交付副本目录，默认 ./loopfix_out）
python loopfix_five_games.py
python loopfix_five_games.py --apply --out D:\loopfix_out

# 五作：跳过 960 字节的 0.1 秒小音效
python loopfix_five_games.py --apply --skip-tiny
# 回退小音效：先把 Bgm.dat.orig 复制回 Bgm.dat，再执行上面的 --skip-tiny

# 五作：独立验证与模型验证
python verify_five_patches.py --ux0 D:\ux0\app
python verify_model_five.py --ux0 D:\ux0\app

# PCSG01157
python p1157_scan2.py --bgm D:\Bgm.dat --json tracks.json
python p1157_fix.py --bgm D:\Bgm.dat --out D:\PCSG01157_Bgm.dat.loopfixed

# PCSG00921
python bgm_margin_audit.py --src D:\Bgm.dat.orig --info D:\BgmInfo.dat
python bgm_fmt_verify.py --src D:\Bgm.dat.orig --info D:\BgmInfo.dat
python bgm_align_loops.py --src D:\Bgm.dat.orig --info D:\BgmInfo.dat --out D:\Bgm.dat.loopfixed
```

## 实测结果（2026-12-16，本机）

| 脚本 | 结果 |
|---|---|
| `loopfix_five_games.py` | 对当前已修复的游戏目录 dry-run：五作 `需修正 = 0`；对五作 `.backup` 的临时副本 `--apply` 后，生成的 `Bgm.dat` 与游戏目录中的修复文件 **SHA-256 逐个一致** |
| `verify_five_patches.py` | 五作全部通过：69/97/95/96/345 个差异字节全部在 `loop_end` 内，修复曲目 40/51/50/52/176 恰好 margin=1024 |
| `verify_model_five.py` | `delay` 全为非负（0 首 < 0），全部曲目 margin=1024 → 「spb=1024 模型对全部曲目成立」 |
| `p1157_scan2.py`（对 `.BACKUP`） | 40 首：7 首无 smpl，33 首原 margin 7~952、`loop_end - fact0 = +255` 全部成立 |
| `p1157_fix.py` | 33 首修改，输出 SHA-256 `eb139115…` 与游戏目录中修复文件一致 |
| `bgm_align_loops.py` | 44 首修改，差异 70 字节，输出 SHA-256 `c68bda04…` 与游戏目录中修复文件一致 |
| `bgm_margin_audit.py` / `bgm_fmt_verify.py` | 对 `.backup`：44 首余量 < 1024；`fact0/frames` 分布 1020.6 ~ 1024.0 |
