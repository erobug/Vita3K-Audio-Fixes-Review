#!/usr/bin/env python3
# -*- coding: utf-8 -*-
r"""PCSG00921 逐曲目格式校验：block_align 与 samples/frame（只读）。

目的：确认规则 `margin = (data_size // block_align) * 1024 - loop_end` 所依赖的前提
——每个 block 1024 samples——对曲目成立。用 fact[0] 反推 samples/frame：
对 ATRAC9，fact[0] 应约等于可解码采样数（count = block_count * 1024 − 编码器 delay，
delay 为几百 samples 量级），因此 fact0 / frames 应接近 1024；偏离可能说明该曲目的
block 模型不同，需要单独检查。

用法：
    python bgm_fmt_verify.py
    python bgm_fmt_verify.py --src D:\stash\Bgm.dat.orig --info D:\ux0\...\PCSG00921\bgm\BgmInfo.dat
"""

import argparse
import io
import os
import struct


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
    d_src, d_info = default_paths()
    ap = argparse.ArgumentParser(description="PCSG00921 block_align 与 samples/frame 校验（只读）")
    ap.add_argument("--src", default=d_src, help=r"Bgm.dat（建议 original；默认 %%APPDATA%%\...\PCSG00921\bgm\Bgm.dat.orig）")
    ap.add_argument("--info", default=d_info, help="BgmInfo.dat")
    args = ap.parse_args()

    with io.open(args.info, "rb") as f:
        info = f.read()
    count = struct.unpack_from("<I", info, 0)[0]
    pairs = []
    off = 8
    for i in range(count):
        o, s = struct.unpack_from("<II", info, off)
        off += 8
        pairs.append((o, s))

    f = io.open(args.src, "rb")
    print("=" * 100)
    print("逐曲目校验：block_align 与 samples/frame 是否一致")
    print("=" * 100)
    print()

    headers = {}
    for i in range(count):
        o, s = pairs[i]
        f.seek(o)
        hdr = f.read(12)
        if hdr[:4] != b"RIFF":
            continue
        total = struct.unpack_from("<I", hdr, 4)[0]
        pos = 12
        fmt = None
        dsize = None
        fact0 = None
        loop_end = None
        while pos + 8 <= total:
            f.seek(o + pos)
            ch = f.read(8)
            if len(ch) < 8:
                break
            cid = ch[:4]
            csz = struct.unpack_from("<I", ch, 4)[0]
            if cid == b"fmt " and csz >= 16:
                f.seek(o + pos + 8)
                d = f.read(min(csz, 40))
                tag = struct.unpack_from("<H", d, 0)[0]
                ch_n = struct.unpack_from("<H", d, 2)[0]
                rate = struct.unpack_from("<I", d, 4)[0]
                avg = struct.unpack_from("<I", d, 8)[0]
                align = struct.unpack_from("<H", d, 12)[0]
                bits = struct.unpack_from("<H", d, 14)[0]
                spb = None
                if csz >= 20:
                    cbsize = struct.unpack_from("<H", d, 16)[0]
                    if cbsize >= 2:
                        spb = struct.unpack_from("<H", d, 18)[0]
                fmt = (tag, ch_n, rate, avg, align, bits, spb)
            elif cid == b"fact" and csz >= 4:
                f.seek(o + pos + 8)
                fact0 = struct.unpack("<I", f.read(4))[0]
            elif cid == b"data":
                dsize = csz
            elif cid == b"smpl" and csz >= 60:
                f.seek(o + pos + 8)
                d = f.read(60)
                loop_end = struct.unpack_from("<I", d, 0x30)[0]
            pos += 8 + csz + (csz & 1)
        headers[i] = (fmt, dsize, fact0, loop_end)

    print("  %-4s %-6s %-4s %-6s %-7s %-10s %-8s %-9s %s" % (
        "idx", "tag", "ch", "align", "spb", "data_size", "fact0", "loop_end", "推算samples/frame"))
    print("  " + "-" * 96)

    spf_set = {}
    for i in range(count):
        fmt, dsize, fact0, loop_end = headers.get(i, (None, None, None, None))
        if fmt is None or dsize is None:
            print("  %-4d <无 fmt/data>" % i)
            continue
        tag, ch, rate, avg, align, bits, spb = fmt
        frames = dsize // align if align else 0
        spf = (fact0 / frames) if (frames and fact0) else None
        spf_set.setdefault(round(spf, 1) if spf else None, []).append(i)
        print("  %-4d 0x%-4X %-4d %-6d %-7s %-10d %-8s %-9s %s" % (
            i, tag, ch, align, spb if spb is not None else "-", dsize, fact0, loop_end,
            ("%.1f" % spf) if spf else "?"))

    print()
    print("=" * 100)
    print("samples/frame 的取值分布")
    print("=" * 100)
    for k, v in sorted(spf_set.items(), key=lambda x: (x[0] is None, x[0])):
        print("  %-8s : %d 首  %s" % (k, len(v), v[:12]))


if __name__ == "__main__":
    main()
