#!/usr/bin/env python3
# -*- coding: utf-8 -*-
r"""五作 BGM 循环修复的模型验证（只读，不做任何修改）。

在修改前确认规则所依赖的模型对本批曲目成立：

    cap   = (data_size // block_align) * 1024      # 每 block 1024 samples
    delay = cap - fact[0]                          # 编码器 priming，应为小段非负值

如果 delay 对全部曲目都落在小范围（几百 samples）内且无负值，则模型成立；若某首曲目
给出巨大或负 delay，则该曲目不遵循 1024 模型，不应按同一规则修改。

早期读到 957.2 不是反例：只有 5 个 block 时，把约 334 samples 的 delay 除以 5 会放大成
66.8/block。本脚本看 delay 本身，不看逐 block 均值。

用法：
    python verify_model_five.py
    python verify_model_five.py --ux0 D:\ux0\app
"""

import argparse
import io
import mmap
import os
import struct

FRAME = 1024

DEFAULT_GAMES = [("PCSG00992", "遥3 Ultimate"),
                 ("PCSG01124", "金色琴弦2 ff"),
                 ("PCSG01211", "金色琴弦3 Full Voice"),
                 ("PCSG01212", "金色琴弦3 AnotherSky"),
                 ("PCSH00275", "金色琴弦4")]


def default_ux0():
    ux0 = os.environ.get("VITA3K_UX0")
    if not ux0:
        appdata = os.environ.get("APPDATA", os.path.expanduser("~"))
        ux0 = os.path.join(appdata, "Vita3K", "Vita3K", "ux0", "app")
    return ux0


def tracks_of(path):
    size = os.path.getsize(path)
    hits = []
    CH = 8 << 20
    with io.open(path, "rb") as f:
        pos = 0
        tail = b""
        while pos < size:
            buf = f.read(CH)
            if not buf:
                break
            data = tail + buf
            base = pos - len(tail)
            i = 0
            while True:
                j = data.find(b"RIFF", i)
                if j < 0:
                    break
                i = j + 1
                if j + 12 > len(data):
                    continue
                if data[j + 8:j + 12] != b"WAVE":
                    continue
                off = base + j
                rs = struct.unpack_from("<I", data, j + 4)[0]
                if rs < 64 or off + 8 + rs > size:
                    continue
                hits.append((off, rs))
            tail = data[-8:]
            pos += len(buf)
    out = []
    for off, rs in hits:
        if out and off < out[-1][0] + 8 + out[-1][1]:
            continue
        out.append((off, rs))
    return out, size


def analyse(path, label=""):
    if not os.path.exists(path):
        return None
    tracks, size = tracks_of(path)
    fh = io.open(path, "rb")
    mm = mmap.mmap(fh.fileno(), 0, access=mmap.ACCESS_READ)
    try:
        rows = []
        for idx, (base, rs) in enumerate(tracks):
            p = 12
            align = fact0 = dsz = smpl = None
            while p + 8 <= rs + 8 and base + p + 8 < len(mm):
                cid = mm[base + p:base + p + 4]
                csz = struct.unpack_from("<I", mm, base + p + 4)[0]
                if cid == b"fmt " and csz >= 16:
                    align = struct.unpack_from("<H", mm, base + p + 8 + 12)[0]
                elif cid == b"fact" and csz >= 4:
                    fact0 = struct.unpack_from("<I", mm, base + p + 8)[0]
                elif cid == b"smpl" and csz >= 60:
                    smpl = base + p + 8
                elif cid == b"data":
                    dsz = csz
                p += 8 + csz + (csz & 1)
            if smpl is None or dsz is None or not align:
                continue
            le = struct.unpack_from("<I", mm, smpl + 0x30)[0]
            ls = struct.unpack_from("<I", mm, smpl + 0x2C)[0]
            blocks = dsz // align
            cap = blocks * FRAME
            rows.append(dict(idx=idx, align=align, dsz=dsz, blocks=blocks, fact0=fact0,
                             le=le, ls=ls, cap=cap, margin=cap - le,
                             delay=(cap - fact0) if fact0 is not None else None,
                             smpl=smpl, base=base))
    finally:
        mm.close()
        fh.close()
    return rows, size, len(tracks)


def main():
    ap = argparse.ArgumentParser(description="五作 BGM 循环修复的模型验证（只读）")
    ap.add_argument("--ux0", default=default_ux0(),
                    help=r"ux0/app 目录（默认 %%APPDATA%%\Vita3K\Vita3K\ux0\app 或 $VITA3K_UX0）")
    ap.add_argument("--games", default="", help="逗号分隔的游戏 ID（默认五个）")
    args = ap.parse_args()

    known = dict(DEFAULT_GAMES)
    if args.games:
        games = [(g.strip(), known.get(g.strip(), g.strip())) for g in args.games.split(",") if g.strip()]
    else:
        games = DEFAULT_GAMES

    print("=" * 100)
    print("模型验证：cap = block_count × 1024，delay = cap − fact[0]（应为一小段非负值）")
    print("=" * 100)
    print()
    all_ok = True
    for gid, label in games:
        path = os.path.join(args.ux0, gid, "bgm", "Bgm.dat")
        r = analyse(path, label)
        if r is None:
            print("%s 缺失: %s" % (gid, path))
            all_ok = False
            continue
        rows, size, ntr = r
        if not rows:
            print("%s  无带 smpl 曲目" % gid)
            all_ok = False
            continue
        delays = sorted(x["delay"] for x in rows if x["delay"] is not None)
        margins = sorted(x["margin"] for x in rows)
        print("%s  %s" % (gid, label))
        print("  文件 = %s" % path)
        print("  曲目=%d  有 smpl=%d" % (ntr, len(rows)))
        if delays:
            print("  delay 范围 = %d ~ %d   (中位 %d)" % (delays[0], delays[-1], delays[len(delays)//2]))
            print("  delay < 0 的曲目 = %d   (若 >0 说明模型不成立)" % sum(1 for d in delays if d < 0))
            if delays[0] < 0:
                all_ok = False
        print("  margin 范围 = %d ~ %d" % (margins[0], margins[-1]))
        print("  margin < 1024 = %d / %d" % (sum(1 for m in margins if m < 1024), len(margins)))
        print("  margin <= 0   = %d   (若 >0 说明 loop_end 超出可解码区)" % sum(1 for m in margins if m <= 0))
        # 按 align 分组统计
        by = {}
        for row in rows:
            by.setdefault(row["align"], []).append(row)
        for a in sorted(by):
            g = by[a]
            dl = [x["delay"] for x in g if x["delay"] is not None]
            print("    align=%-4d 数量=%-4d delay=%s~%s  唯一fact0=%d 唯一dsize=%d"
                  % (a, len(g), min(dl) if dl else "-", max(dl) if dl else "-",
                     len(set(x["fact0"] for x in g)), len(set(x["dsz"] for x in g))))
        print()

    print(">>> %s <<<" % ("spb=1024 模型对全部曲目成立，可按同一规则修正"
                           if all_ok else "模型在部分曲目上不成立，请先检查后再修正"))


if __name__ == "__main__":
    main()
