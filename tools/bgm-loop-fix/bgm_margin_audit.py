#!/usr/bin/env python3
# -*- coding: utf-8 -*-
r"""PCSG00921 全曲目 loop_end 余量审计（只读，不修改文件）。

规则（在 PCSG00921 曲目 #3 上经 7 组实验确定）：

    margin = (data_size // block_align) * 1024 - loop_end

    margin >= 1024（一个 ATRAC9 superframe） -> 循环
    margin <  1024                          -> 播一遍后停止

`block_align` 从每首曲目的 `fmt ` 块读取（448 / 320 / 192 等），不从固定 448 假设。

注意：要检查原始发布数据，请传未修改的 `Bgm.dat.orig`；游戏目录下已修复的 `Bgm.dat`
会得到「余量全部 1024」的结果，那是修复后的状态。

用法：
    python bgm_margin_audit.py
    python bgm_margin_audit.py --src D:\stash\Bgm.dat.orig --info D:\ux0\...\PCSG00921\bgm\BgmInfo.dat
"""

import argparse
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
    d_src, d_info = default_paths()
    ap = argparse.ArgumentParser(description="PCSG00921 全曲目 loop_end 余量审计（只读）")
    ap.add_argument("--src", default=d_src,
                    help=r"待审计的 Bgm.dat（原始数据用 Bgm.dat.orig；默认 %%APPDATA%%\...\PCSG00921\bgm\Bgm.dat.orig）")
    ap.add_argument("--info", default=d_info, help="BgmInfo.dat（曲目偏移/大小表）")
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

    def chunks(idx):
        o, s = pairs[idx]
        f.seek(o)
        hdr = f.read(12)
        if hdr[:4] != b"RIFF":
            return None
        total = struct.unpack_from("<I", hdr, 4)[0]
        pos = 12
        out = []
        while pos + 8 <= total:
            f.seek(o + pos)
            ch = f.read(8)
            if len(ch) < 8:
                break
            cid = ch[:4]
            csz = struct.unpack_from("<I", ch, 4)[0]
            out.append((cid, pos, csz))
            pos += 8 + csz + (csz & 1)
        return total, out

    def info_of(idx):
        """Return dict with data cap, fact0, smpl loop end, or None."""
        r = chunks(idx)
        if not r:
            return None
        total, lst = r
        dsize = None
        align = None
        for cid, pos, csz in lst:
            if cid == b"data":
                dsize = csz
            elif cid == b"fmt " and csz >= 16:
                f.seek(pairs[idx][0] + pos + 8 + 12)
                align = struct.unpack("<H", f.read(2))[0]
        if dsize is None or not align:
            return None

        fact0 = None
        for cid, pos, csz in lst:
            if cid == b"fact" and csz >= 4:
                f.seek(pairs[idx][0] + pos + 8)
                fact0 = struct.unpack("<I", f.read(4))[0]
        loop_start = loop_end = play = None
        nloops = 0
        for cid, pos, csz in lst:
            if cid == b"smpl" and csz >= 60:
                f.seek(pairs[idx][0] + pos + 8)
                d = f.read(60)
                nloops = struct.unpack_from("<I", d, 0x1C)[0]
                loop_start = struct.unpack_from("<I", d, 0x2C)[0]
                loop_end = struct.unpack_from("<I", d, 0x30)[0]
                play = struct.unpack_from("<I", d, 0x38)[0]

        frames = dsize // align
        data_cap = frames * FRAME
        return {
            "size": pairs[idx][1],
            "align": align,
            "data_size": dsize,
            "frames": frames,
            "data_cap": data_cap,
            "fact0": fact0,
            "loop_start": loop_start,
            "loop_end": loop_end,
            "play": play,
            "nloops": nloops,
        }

    print("=" * 104)
    print("PCSG00921 全 %d 首曲目的 loop_end 余量检查" % count)
    print("数据源: %s" % args.src)
    print("=" * 104)
    print()
    print("  %-4s %-6s %-10s %-9s %-10s %-9s %-8s %-8s %s" % (
        "idx", "align", "loop_end", "data上限", "余量", "余量ms", "fact0", "状态", "判定"))
    print("  " + "-" * 96)

    risky = []
    no_smpl = []
    for i in range(count):
        it = info_of(i)
        if not it:
            print("  %-4d <无法解析>" % i)
            continue
        if it["loop_end"] is None:
            no_smpl.append(i)
            print("  %-4d %-6s %-10s %-9d %-10s %-9s %-8s %-8s %s" % (
                i, it["align"], "-", it["data_cap"], "-", "-", it["fact0"], "无smpl", "一次性"))
            continue
        margin = it["data_cap"] - it["loop_end"]
        ms = margin / 48.0
        bad = margin < FRAME
        status = "危险" if bad else "OK"
        verdict = "★不循环" if bad else "循环"
        if bad:
            risky.append((i, margin, it))
        print("  %-4d %-6d %-10d %-9d %-10d %-9.1f %-8s %-8s %s" % (
            i, it["align"], it["loop_end"], it["data_cap"], margin, ms,
            it["fact0"], status, verdict))

    print()
    print("=" * 96)
    print("汇总")
    print("=" * 96)
    print("  总曲目             = %d" % count)
    print("  无 smpl（一次性）  = %d  %s" % (len(no_smpl), no_smpl))
    print("  有 smpl            = %d" % (count - len(no_smpl)))
    print("  余量 >= 1024（安全）= %d" % (count - len(no_smpl) - len(risky)))
    print("  余量 <  1024（不循环）= %d" % len(risky))
    print()
    if risky:
        print("  ★ 受影响的曲目（余量不足一个 superframe，不循环）:")
        for i, margin, it in risky:
            print("     #%-2d  loop_end=%d  data上限=%d  余量=%d samples (%.1f ms)  "
                  "loop 区间 %.2f s -> %.2f s" % (
                      i, it["loop_end"], it["data_cap"], margin, margin / 48.0,
                      it["loop_start"] / 48000.0, it["loop_end"] / 48000.0))
    else:
        print("  未发现余量不足的曲目")


if __name__ == "__main__":
    main()
