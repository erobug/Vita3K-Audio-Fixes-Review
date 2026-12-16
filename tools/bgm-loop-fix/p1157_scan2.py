#!/usr/bin/env python3
# -*- coding: utf-8 -*-
r"""PCSG01157 Bgm.dat 全曲目扫描与循环余量审计（只读，不修改文件）。

规则（在 PCSG00921 曲目 #3 上经 7 组实验确定）：

    margin = (data_size // block_align) * 1024 - loop_end

    margin >= 1024（一个 ATRAC9 superframe） -> 循环
    margin <  1024                          -> 播一遍后停止

`loop_end % 256` / `% 1024` 是否为 0 与结果无关。

PCSG01157：40 首曲目，7 首无 smpl，33 首带 smpl，全部 loop_end - fact[0] = +255、
margin < 1024（7 ~ 952 samples）。

曲目定位：曲目之间用零填充对齐到 0x1000，不能用「上一个大小」顺序遍历；这里扫描
RIFF....WAVE 头，校验 RIFF 声明大小落在文件内，并丢弃落在前一首曲目区间内的假命中。

用法：
    python p1157_scan2.py
    python p1157_scan2.py --bgm D:\some\Bgm.dat --json tracks.json

默认 Bgm.dat 位于 %APPDATA%\Vita3K\Vita3K\ux0\app\PCSG01157\bgm\Bgm.dat
（或环境变量 VITA3K_UX0 指向的 app 目录）。
"""

import argparse
import io
import os
import struct

FRAME = 1024


def default_bgm():
    ux0 = os.environ.get("VITA3K_UX0")
    if not ux0:
        appdata = os.environ.get("APPDATA", os.path.expanduser("~"))
        ux0 = os.path.join(appdata, "Vita3K", "Vita3K", "ux0", "app")
    d = os.path.join(ux0, "PCSG01157", "bgm")
    # 优先取未修复的原始数据（修复/审计原状态时用）
    for name in ("Bgm.dat.orig", "Bgm.dat.BACKUP", "Bgm.dat.backup", "Bgm.dat"):
        cand = os.path.join(d, name)
        if os.path.exists(cand):
            return cand
    return os.path.join(d, "Bgm.dat")


def main():
    ap = argparse.ArgumentParser(description="PCSG01157 Bgm.dat 全曲目扫描与余量审计（只读）")
    ap.add_argument("--bgm", default=default_bgm(),
                    help=r"Bgm.dat 路径（默认 %%APPDATA%%\Vita3K\Vita3K\ux0\app\PCSG01157\bgm\Bgm.dat）")
    ap.add_argument("--json", default=None, help="可选：把逐曲目结果写入该 JSON 文件")
    args = ap.parse_args()

    with io.open(args.bgm, "rb") as f:
        data = f.read()
    size = len(data)
    print("=" * 104)
    print("PCSG01157 Bgm.dat 全曲目扫描")
    print("=" * 104)
    print("  文件       = %s" % args.bgm)
    print("  文件大小   = %d (%.2f MB)" % (size, size / 1048576.0))
    print()

    # 收集文件内所有完整的 RIFF....WAVE
    raw = []
    i = 0
    while True:
        j = data.find(b"RIFF", i)
        if j < 0:
            break
        i = j + 1
        if j + 12 > size:
            continue
        if data[j + 8:j + 12] != b"WAVE":
            continue
        riff_size = struct.unpack_from("<I", data, j + 4)[0]
        end = j + 8 + riff_size
        if riff_size < 64 or end > size:
            continue
        raw.append((j, riff_size, end))

    # 丢弃落在前一首曲目区间内的假命中（压缩数据里偶然出现的 "RIFF"）
    tracks = []
    for cand in raw:
        if tracks and cand[0] < tracks[-1][2]:
            continue
        tracks.append(cand)

    print("  RIFF/WAVE 候选项 = %d" % len(raw))
    print("  去重后曲目       = %d" % len(tracks))
    covered = sum(t[1] + 8 for t in tracks)
    print("  覆盖字节         = %d (%.2f%%)" % (covered, covered * 100.0 / size))
    print()
    if len(tracks) > 1:
        gaps = [b[0] - a[2] for a, b in zip(tracks, tracks[1:])]
        print("  曲目间间隙: 最小=%d 最大=%d（0 表示紧邻，非 0 为对齐填充）" % (min(gaps), max(gaps)))
        print()

    print("=" * 104)
    print("逐曲目解析")
    print("=" * 104)
    print()
    print("  %-4s %-9s %-5s %-6s %-10s %-10s %-10s %-8s %s" % (
        "idx", "offset", "ch", "align", "data_size", "fact0", "loop_end", "余量", "判定"))
    print("  " + "-" * 100)

    res = []
    no_smpl = []
    bad = []
    for idx, (base, riff_size, end) in enumerate(tracks):
        pos = 12
        fmt = None
        dsize = None
        fact0 = None
        loop_start = loop_end = None
        while pos + 8 <= riff_size + 8:
            if base + pos + 8 > size:
                break
            ch = data[base + pos:base + pos + 8]
            if len(ch) < 8:
                break
            cid = ch[:4]
            csz = struct.unpack_from("<I", ch, 4)[0]
            if cid == b"fmt " and csz >= 16:
                d = data[base + pos + 8:base + pos + 8 + min(csz, 40)]
                tag = struct.unpack_from("<H", d, 0)[0]
                chn = struct.unpack_from("<H", d, 2)[0]
                rate = struct.unpack_from("<I", d, 4)[0]
                avg = struct.unpack_from("<I", d, 8)[0]
                align = struct.unpack_from("<H", d, 12)[0]
                bits = struct.unpack_from("<H", d, 14)[0]
                fmt = (tag, chn, rate, avg, align, bits)
            elif cid == b"fact" and csz >= 4:
                fact0 = struct.unpack_from("<I", data, base + pos + 8)[0]
            elif cid == b"data":
                dsize = csz
            elif cid == b"smpl" and csz >= 60:
                d = data[base + pos + 8:base + pos + 8 + 60]
                loop_start = struct.unpack_from("<I", d, 0x2C)[0]
                loop_end = struct.unpack_from("<I", d, 0x30)[0]
            pos += 8 + csz + (csz & 1)

        if fmt is None or dsize is None:
            bad.append(idx)
            print("  %-4d 0x%-7X <解析失败 fmt=%s data=%s>" % (idx, base, fmt is not None, dsize))
            continue

        tag, chn, rate, avg, align, bits = fmt
        if loop_end is None:
            no_smpl.append(idx)
            print("  %-4d 0x%-7X %-5d %-6d %-10d %-10s %-10s %-8s %s" % (
                idx, base, chn, align, dsize, fact0, "-", "-", "无smpl"))
            continue

        frames = dsize // align if align else 0
        cap = frames * FRAME
        margin = cap - loop_end
        verdict = "循环" if margin >= FRAME else "★不循环"
        res.append({
            "idx": idx, "base": base, "align": align, "dsize": dsize, "fact0": fact0,
            "frames": frames, "cap": cap, "loop_start": loop_start,
            "loop_end": loop_end, "margin": margin, "verdict": verdict,
        })
        print("  %-4d 0x%-7X %-5d %-6d %-10d %-10d %-10d %-8d %s" % (
            idx, base, chn, align, dsize, fact0, loop_end, margin, verdict))

    print()
    print("=" * 104)
    print("汇总")
    print("=" * 104)
    print("  曲目总数          = %d" % len(tracks))
    print("  解析失败          = %d  %s" % (len(bad), bad))
    print("  无 smpl（一次性） = %d  %s" % (len(no_smpl), no_smpl))
    print("  余量 >= 1024（循环）   = %d" % sum(1 for r in res if r["margin"] >= FRAME))
    print("  余量 <  1024（不循环） = %d" % sum(1 for r in res if r["margin"] < FRAME))
    if res:
        margins = [r["margin"] for r in res]
        print("  余量范围          = %d ~ %d samples" % (min(margins), max(margins)))
        diffs = [r["loop_end"] - r["fact0"] for r in res if r["fact0"] is not None]
        if diffs:
            from collections import Counter
            c = Counter(diffs)
            print()
            print("  loop_end - fact0 分布:")
            for k, v in c.most_common(8):
                print("    %+d -> %d 首" % (k, v))

    if args.json:
        import json
        out = {
            "file": args.bgm,
            "size": size,
            "tracks": res,
            "no_smpl": no_smpl,
        }
        with io.open(args.json, "w", encoding="utf-8", newline="\n") as f:
            f.write(json.dumps(out, indent=1, ensure_ascii=False))
        print()
        print("  结果已保存: %s" % args.json)


if __name__ == "__main__":
    main()
