#!/usr/bin/env python3
# -*- coding: utf-8 -*-
r"""PCSG01157 Bgm.dat 循环修复：生成修复副本（不修改源文件）。

规则（在 PCSG00921 曲目 #3 上经 7 组实验确定）：

    margin = (data_size // block_align) * 1024 - loop_end

    margin >= 1024（一个 ATRAC9 superframe） -> 循环
    margin <  1024                          -> 播一遍后停止

修复：仅对 margin < 1024 的曲目，把 loop_end 改为 (loop_end // 1024) * 1024；
此时等价于 cap - 1024（cap = (data_size // block_align) * 1024），修改后 margin 恰为 1024。
只改 smpl 块中 loop_end 一个字段（4 字节），文件大小不变。

PCSG01157：40 首曲目，7 首无 smpl（#8 #9 #13 #26 #27 #28 #29），33 首带 smpl 全部
loop_end - fact[0] = +255、margin 7 ~ 952；修复后 33 首全部 margin = 1024，差异 58 字节
（33 首中部分高位字节相同）。

用法：
    python p1157_fix.py
    python p1157_fix.py --bgm D:\some\Bgm.dat --out D:\out\PCSG01157_Bgm.dat.loopfixed
"""

import argparse
import hashlib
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


def locate_tracks(data):
    """扫描 RIFF....WAVE 头，返回去重后的 [(base, riff_size, end)]。"""
    size = len(data)
    raw = []
    i = 0
    while True:
        j = data.find(b"RIFF", i)
        if j < 0:
            break
        i = j + 1
        if j + 12 > size or data[j + 8:j + 12] != b"WAVE":
            continue
        riff_size = struct.unpack_from("<I", data, j + 4)[0]
        end = j + 8 + riff_size
        if riff_size < 64 or end > size:
            continue
        raw.append((j, riff_size, end))
    tracks = []
    for cand in raw:
        if tracks and cand[0] < tracks[-1][2]:
            continue
        tracks.append(cand)
    return tracks


def main():
    ap = argparse.ArgumentParser(description="PCSG01157 Bgm.dat 循环修复（生成副本，不改源文件）")
    ap.add_argument("--bgm", default=default_bgm(),
                    help=r"源 Bgm.dat（默认 %%APPDATA%%\Vita3K\Vita3K\ux0\app\PCSG01157\bgm\Bgm.dat）")
    ap.add_argument("--out", default=os.path.join(os.getcwd(), "PCSG01157_Bgm.dat.loopfixed"),
                    help="输出文件（默认 ./PCSG01157_Bgm.dat.loopfixed）")
    args = ap.parse_args()

    with io.open(args.bgm, "rb") as f:
        orig = f.read()
    data = bytearray(orig)
    size = len(data)
    print("=" * 104)
    print("PCSG01157 Bgm.dat 循环修复")
    print("=" * 104)
    print("  源文件   = %s" % args.bgm)
    print("  大小     = %d (%.2f MB)" % (size, size / 1048576.0))
    print("  SHA-256  = %s" % hashlib.sha256(data).hexdigest())
    print()

    tracks = locate_tracks(data)
    print("  曲目数 = %d" % len(tracks))
    print()

    print("=" * 104)
    print("逐曲目判定与修改")
    print("=" * 104)
    print()
    print("  %-4s %-9s %-6s %-4s %-10s %-11s %-11s %-7s %-8s %-9s %s" % (
        "idx", "offset", "align", "blk", "原 loop_end", "新 loop_end", "减少",
        "原余量", "新余量", "减少ms", "状态"))
    print("  " + "-" * 104)

    changed = []
    no_smpl = []
    already = []
    skipped = []
    for idx, (base, riff_size, end) in enumerate(tracks):
        pos = 12
        align = dsz = smpl_payload = None
        while pos + 8 <= riff_size + 8:
            if base + pos + 8 > size:
                break
            cid = data[base + pos:base + pos + 4]
            csz = struct.unpack_from("<I", data, base + pos + 4)[0]
            if cid == b"fmt " and csz >= 16:
                align = struct.unpack_from("<H", data, base + pos + 8 + 12)[0]
            elif cid == b"data":
                dsz = csz
            elif cid == b"smpl" and csz >= 60:
                smpl_payload = base + pos + 8
            pos += 8 + csz + (csz & 1)

        if smpl_payload is None:
            no_smpl.append(idx)
            print("  %-4d 0x%-7X %-6s %-4s %-10s %-11s %-11s %-7s %-8s %-9s %s" % (
                idx, base, "-", "-", "-", "-", "-", "-", "-", "-", "无 smpl"))
            continue

        loop_start = struct.unpack_from("<I", data, smpl_payload + 0x2C)[0]
        loop_end = struct.unpack_from("<I", data, smpl_payload + 0x30)[0]
        if not align or dsz is None:
            skipped.append(idx)
            print("  %-4d 0x%-7X %-6s %-4s %-10s %-11s %-11s %-7s %-8s %-9s %s" % (
                idx, base, align, "-", loop_end, "-", "-", "-", "-", "-", "缺少 fmt/data"))
            continue

        blocks = dsz // align
        cap = blocks * FRAME
        margin = cap - loop_end

        if margin >= FRAME:
            already.append(idx)
            print("  %-4d 0x%-7X %-6d %-4d %-10d %-11s %-11s %-7d %-8s %-9s %s" % (
                idx, base, align, blocks, loop_end, "-", "-", margin, "-", "-", "余量充足，不改"))
            continue

        new_end = (loop_end // FRAME) * FRAME
        delta = loop_end - new_end
        if new_end <= loop_start:
            skipped.append(idx)
            print("  %-4d 0x%-7X %-6d %-4d %-10d %-11s %-11s %-7d %-8s %-9s %s" % (
                idx, base, align, blocks, loop_end, "-", "-", margin, "-", "-", "跳过(会倒置)"))
            continue

        struct.pack_into("<I", data, smpl_payload + 0x30, new_end)
        changed.append((idx, loop_start, loop_end, new_end, delta, margin, cap - new_end,
                        smpl_payload))
        print("  %-4d 0x%-7X %-6d %-4d %-10d %-11d %-11d %-7d %-8d %-9.1f %s" % (
            idx, base, align, blocks, loop_end, new_end, delta, margin,
            cap - new_end, delta / 48.0, "已修正"))

    print()
    print("=" * 104)
    print("汇总")
    print("=" * 104)
    print("  已修正            = %d 首" % len(changed))
    print("  无 smpl（一次性） = %d 首  %s" % (len(no_smpl), no_smpl))
    print("  余量已充足        = %d 首  %s" % (len(already), already))
    print("  跳过              = %d 首  %s" % (len(skipped), skipped))
    if changed:
        d = [c[4] for c in changed]
        print("  减少量范围        = %d ~ %d samples (%.1f ~ %.1f ms)" % (
            min(d), max(d), min(d) / 48.0, max(d) / 48.0))
        print("  平均减少          = %.1f samples (%.1f ms)" % (sum(d) / len(d), sum(d) / len(d) / 48.0))
        print("  修复后余量        = %s" % sorted(set(c[6] for c in changed)))

    out_dir = os.path.dirname(os.path.abspath(args.out))
    os.makedirs(out_dir, exist_ok=True)
    with io.open(args.out, "wb") as f:
        f.write(data)

    print()
    print("  输出     = %s" % args.out)
    print("  大小     = %d (源文件大小不变: %s)" % (len(data), len(data) == size))
    print("  SHA-256  = %s" % hashlib.sha256(data).hexdigest())

    # 完整性检查：差异字节必须全部落在本次修改曲目的 loop_end 字段 4 字节内
    diff = [i for i in range(size) if orig[i] != data[i]]
    allowed = set()
    for c in changed:
        field = c[7] + 0x30
        for k in range(4):
            allowed.add(field + k)
    outside = [i for i in diff if i not in allowed]
    print()
    print("  差异字节 = %d（≤ %d = %d 首 x 4 字节）  全部落在 loop_end 字段内 = %s" % (
        len(diff), len(changed) * 4, len(changed), not outside))
    if outside:
        print("    !! 越界位置: %s" % ["0x%X" % x for x in outside[:10]])
    print()
    print("  抽查（新 loop_end 必须 % 1024 == 0，且余量 = 1024）:")
    for c in changed[:5]:
        idx, ls, old, new, dlt, m_old, m_new, smpl = c
        print("    #%-2d loop_end %d -> %d (%%1024=%d, 余量 %d -> %d, loop_start=%d)" % (
            idx, old, new, new % FRAME, m_old, m_new, ls))


if __name__ == "__main__":
    main()
