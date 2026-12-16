#!/usr/bin/env python3
# -*- coding: utf-8 -*-
r"""PCSG00921 Bgm.dat 循环修复（按 BgmInfo.dat 定位曲目，生成修复副本，不修改源文件）。

规则（在 PCSG00921 曲目 #3 上经 7 组实验确定）：

    margin = (data_size // block_align) * 1024 - loop_end

    margin >= 1024（一个 ATRAC9 superframe） -> 循环
    margin <  1024                          -> 播一遍后停止

`loop_end % 256` / `% 1024` 是否为 0 与结果无关；「loop_end 必须对齐帧边界」的旧说法已作废。

修复：仅对 margin < 1024 的曲目，把 loop_end 改为 (loop_end // 1024) * 1024；
此时等价于 cap - 1024（cap = (data_size // block_align) * 1024），修改后 margin 恰为 1024。
只改 smpl 块中 loop_end 一个字段（4 字节），文件大小不变。

PCSG00921：47 首曲目（3 首无 smpl，#29/#31/#35），44 首带 smpl 全部
loop_end - fact[0] = +255、margin 1 ~ 1011；修复后 44 首全部 margin = 1024，差异 70 字节。

用法：
    python bgm_align_loops.py
    python bgm_align_loops.py --src D:\path\Bgm.dat.orig --info D:\path\BgmInfo.dat \
        --out D:\path\Bgm.dat.loopfixed
"""

import argparse
import hashlib
import io
import os
import struct

FRAME = 1024


def default_paths():
    ux0 = os.environ.get("VITA3K_UX0")
    if not ux0:
        appdata = os.environ.get("APPDATA", os.path.expanduser("~"))
        ux0 = os.path.join(appdata, "Vita3K", "Vita3K", "ux0", "app")
    d = os.path.join(ux0, "PCSG00921", "bgm")
    src = os.path.join(d, "Bgm.dat.orig")
    if not os.path.exists(src):
        for name in ("Bgm.dat.backup", "Bgm.dat"):
            cand = os.path.join(d, name)
            if os.path.exists(cand):
                src = cand
                break
    return src, os.path.join(d, "BgmInfo.dat")


def main():
    d_bgm, d_info = default_paths()
    ap = argparse.ArgumentParser(description="PCSG00921 Bgm.dat loop_end 修复（生成副本，不改源文件）")
    ap.add_argument("--src", default=d_bgm,
                    help=r"源 Bgm.dat（建议传未修改的 Bgm.dat.orig；默认 %%APPDATA%%\...\PCSG00921\bgm\Bgm.dat）")
    ap.add_argument("--info", default=d_info, help="BgmInfo.dat（曲目偏移/大小表）")
    ap.add_argument("--out", default=os.path.join(os.getcwd(), "Bgm.dat.loopfixed"),
                    help="输出文件（默认 ./Bgm.dat.loopfixed）")
    args = ap.parse_args()

    with io.open(args.src, "rb") as f:
        data = bytearray(f.read())
    with io.open(args.info, "rb") as f:
        info = f.read()
    count = struct.unpack_from("<I", info, 0)[0]
    pairs = []
    off = 8
    for i in range(count):
        o, s = struct.unpack_from("<II", info, off)
        off += 8
        pairs.append((o, s))

    print("源文件  = %s" % args.src)
    print("Info    = %s" % args.info)
    print("大小    = %d 字节" % len(data))
    print("SHA-256 = %s" % hashlib.sha256(data).hexdigest())
    print()

    def iter_chunks(base, size):
        """Yield (cid, abs_payload_offset, csz) for one RIFF track."""
        pos = 12
        while pos + 8 <= size:
            ch = bytes(data[base + pos:base + pos + 8])
            if len(ch) < 8:
                return
            cid = ch[:4]
            csz = struct.unpack_from("<I", ch, 4)[0]
            yield cid, base + pos + 8, csz
            pos += 8 + csz + (csz & 1)

    print("=" * 100)
    print("逐曲目判定与修复")
    print("=" * 100)
    print()
    print("  %-4s %-6s %-11s %-11s %-7s %-8s %-8s %-9s %s" % (
        "idx", "align", "原 loop_end", "新 loop_end", "减少", "原余量", "新余量", "减少ms", "状态"))
    print("  " + "-" * 96)

    changed = []
    no_smpl = []
    already = []
    skipped = []
    for i in range(count):
        base, size = pairs[i]
        if bytes(data[base:base + 4]) != b"RIFF":
            continue
        riff_size = struct.unpack_from("<I", data, base + 4)[0]

        align = None
        smpl_payload = None
        dsz = None
        for cid, poff, csz in iter_chunks(base, riff_size + 8):
            if cid == b"fmt " and csz >= 16:
                align = struct.unpack_from("<H", data, poff + 12)[0]
            elif cid == b"data":
                dsz = csz
            elif cid == b"smpl" and csz >= 60:
                smpl_payload = poff

        if smpl_payload is None:
            no_smpl.append(i)
            print("  %-4d %-6s %-11s %-11s %-7s %-8s %-8s %-9s %s" % (
                i, "-", "-", "-", "-", "-", "-", "-", "无 smpl"))
            continue

        loop_off = smpl_payload + 0x30   # loop[0].end
        loop_start = struct.unpack_from("<I", data, smpl_payload + 0x2C)[0]
        loop_end = struct.unpack_from("<I", data, smpl_payload + 0x30)[0]
        if not align or dsz is None:
            skipped.append(i)
            print("  %-4d %-6s %-11d %-11s %-7s %-8s %-8s %-9s %s" % (
                i, align, loop_end, "-", "-", "-", "-", "-", "缺少 fmt/data"))
            continue

        cap = (dsz // align) * FRAME
        margin = cap - loop_end
        new_end = (loop_end // FRAME) * FRAME
        delta = loop_end - new_end

        if margin >= FRAME:
            already.append(i)
            print("  %-4d %-6d %-11d %-11s %-7s %-8d %-8s %-9s %s" % (
                i, align, loop_end, "-", "-", margin, "-", "-", "余量充足，不改"))
            continue

        # 不允许把 loop 区间压到 loop_start 以下。
        if new_end <= loop_start:
            skipped.append(i)
            print("  %-4d %-6d %-11d %-11s %-7s %-8d %-8s %-9s %s" % (
                i, align, loop_end, "-", "-", margin, "-", "-", "跳过(会倒置)"))
            continue

        struct.pack_into("<I", data, loop_off, new_end)
        changed.append((i, loop_end, new_end, delta, margin, cap - new_end, smpl_payload))
        print("  %-4d %-6d %-11d %-11d %-7d %-8d %-8d %-9.1f %s" % (
            i, align, loop_end, new_end, delta, margin, cap - new_end,
            delta / 48.0, "已修正"))

    print()
    print("=" * 100)
    print("汇总")
    print("=" * 100)
    print("  已修正            = %d 首" % len(changed))
    print("  无 smpl（一次性） = %d 首  %s" % (len(no_smpl), no_smpl))
    print("  余量已充足        = %d 首  %s" % (len(already), already))
    print("  跳过              = %d 首  %s" % (len(skipped), skipped))
    if changed:
        deltas = [c[3] for c in changed]
        print("  减少量范围 = %d ~ %d samples (%.1f ~ %.1f ms)" % (
            min(deltas), max(deltas), min(deltas) / 48.0, max(deltas) / 48.0))
        print("  平均减少   = %.1f samples (%.1f ms)" % (
            sum(deltas) / len(deltas), sum(deltas) / len(deltas) / 48.0))
        print("  修复后余量 = %s" % sorted(set(c[5] for c in changed)))

    out_dir = os.path.dirname(os.path.abspath(args.out))
    os.makedirs(out_dir, exist_ok=True)
    with io.open(args.out, "wb") as f:
        f.write(data)
    print()
    print("已写出 = %s" % args.out)
    print("大小   = %d 字节（与原文件相同: %s）" % (len(data), len(data) == os.path.getsize(args.src)))
    print("SHA-256 = %s" % hashlib.sha256(data).hexdigest())

    # Verify every edit is inside a smpl chunk's loop[0].end field (4 bytes).
    with io.open(args.src, "rb") as f:
        orig = f.read()
    diff = [i for i in range(len(orig)) if orig[i] != data[i]]
    allowed = set()
    for c in changed:
        field = c[6] + 0x30
        for k in range(4):
            allowed.add(field + k)
    outside = [i for i in diff if i not in allowed]
    print()
    print("差异字节数 = %d（≤ %d = %d 首 x 4 字节）  全部落在 loop_end 字段内 = %s" % (
        len(diff), len(changed) * 4, len(changed), not outside))
    if outside:
        print("  !! 越界位置: %s" % ["0x%X" % x for x in outside[:10]])


if __name__ == "__main__":
    main()
