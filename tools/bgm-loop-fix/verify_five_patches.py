#!/usr/bin/env python3
# -*- coding: utf-8 -*-
r"""五作 BGM 循环修复的独立验证（只读）：对比 Bgm.dat.orig 与 Bgm.dat。

不信任修改脚本，从磁盘文件重新计算：
  1. 文件大小不变；
  2. 每个差异字节都落在某首曲目 smpl 块的 loop_end 字段（smpl_payload + 0x30..0x33）内；
  3. smpl 块其它字段（loop_start / play_count 等）未变；
  4. 修改后的曲目全部 margin >= 1024（margin = (data_size // block_align) * 1024 - loop_end）；
  5. loop 区间未倒置（loop_start < loop_end）；
  6. align / fact[0] / data 大小未变；
  7. 差异字节数 ≤ 修改曲目数 × 4。

用法：
    python verify_five_patches.py
    python verify_five_patches.py --ux0 D:\ux0\app
    python verify_five_patches.py --games PCSG00992,PCSG01124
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


def tracks_of(data, size):
    hits = []
    i = 0
    while True:
        j = data.find(b"RIFF", i, size)
        if j < 0:
            break
        i = j + 1
        if j + 12 > size or data[j + 8:j + 12] != b"WAVE":
            continue
        rs = struct.unpack_from("<I", data, j + 4)[0]
        if rs < 64 or j + 8 + rs > size:
            continue
        hits.append((j, rs))
    out = []
    for off, rs in hits:
        if out and off < out[-1][0] + 8 + out[-1][1]:
            continue
        out.append((off, rs))
    return out


def parse(data, size):
    """Return (list of track dicts, set of allowed loop_end byte offsets)."""
    rows = []
    fields = set()
    for idx, (base, rs) in enumerate(tracks_of(data, size)):
        p = 12
        align = dsz = smpl = fact0 = None
        while p + 8 <= rs + 8 and base + p + 8 < size:
            cid = data[base + p:base + p + 4]
            csz = struct.unpack_from("<I", data, base + p + 4)[0]
            if cid == b"fmt " and csz >= 16:
                align = struct.unpack_from("<H", data, base + p + 8 + 12)[0]
            elif cid == b"fact" and csz >= 4:
                fact0 = struct.unpack_from("<I", data, base + p + 8)[0]
            elif cid == b"smpl" and csz >= 60:
                smpl = base + p + 8
            elif cid == b"data":
                dsz = csz
            p += 8 + csz + (csz & 1)
        if smpl is None:
            continue
        for k in range(4):
            fields.add(smpl + 0x30 + k)
        ls = struct.unpack_from("<I", data, smpl + 0x2C)[0]
        le = struct.unpack_from("<I", data, smpl + 0x30)[0]
        pc = struct.unpack_from("<I", data, smpl + 0x38)[0]
        rows.append(dict(idx=idx, align=align, dsz=dsz, fact0=fact0, ls=ls, le=le, pc=pc,
                         cap=(dsz // align) * FRAME if align and dsz else None))
    return rows, fields


def diff_bytes(a, b, chunk=1 << 24):
    """Return (count, list of offsets outside allowed fields) via chunked compare."""
    diffs = []
    n = len(a)
    pos = 0
    while pos < n:
        ca = a[pos:pos + chunk]
        cb = b[pos:pos + chunk]
        if ca != cb:
            for k in range(len(ca)):
                if ca[k] != cb[k]:
                    diffs.append(pos + k)
        pos += chunk
    return diffs


def main():
    ap = argparse.ArgumentParser(description="五作 BGM 循环修复独立验证（只读）")
    ap.add_argument("--ux0", default=default_ux0(),
                    help=r"ux0/app 目录（默认 %%APPDATA%%\Vita3K\Vita3K\ux0\app 或 $VITA3K_UX0）")
    ap.add_argument("--games", default="", help="逗号分隔的游戏 ID（默认五个）")
    args = ap.parse_args()

    if args.games:
        known = dict(DEFAULT_GAMES)
        games = [(g.strip(), known.get(g.strip(), g.strip())) for g in args.games.split(",") if g.strip()]
    else:
        games = DEFAULT_GAMES

    print("=" * 104)
    print("五作 BGM 循环修复的独立验证")
    print("=" * 104)
    print()

    all_ok = True
    for gid, label in games:
        bgm = os.path.join(args.ux0, gid, "bgm")
        cur = os.path.join(bgm, "Bgm.dat")
        org = None
        for name in ("Bgm.dat.orig", "Bgm.dat.backup", "Bgm.dat.BACKUP"):
            cand = os.path.join(bgm, name)
            if os.path.exists(cand):
                org = cand
                break
        print("%s  %s" % (gid, label))
        if org is None or not os.path.exists(cur):
            print("  !! 文件或备份缺失（查找 Bgm.dat.orig / Bgm.dat.backup）")
            all_ok = False
            print()
            continue
        if os.path.basename(org) != "Bgm.dat.orig":
            print("  使用备份: %s" % os.path.basename(org))

        ok = True
        with io.open(org, "rb") as fa, io.open(cur, "rb") as fb:
            ma = mmap.mmap(fa.fileno(), 0, access=mmap.ACCESS_READ)
            mb = mmap.mmap(fb.fileno(), 0, access=mmap.ACCESS_READ)
            if len(ma) != len(mb):
                print("  !! 大小不同: %d vs %d" % (len(ma), len(mb)))
                ok = False
            else:
                print("  大小不变 = True (%d)" % len(mb))
                rows_o, fields = parse(ma, len(ma))
                rows_n, fields_n = parse(mb, len(mb))

                diff = diff_bytes(ma, mb)
                outside = [i for i in diff if i not in fields]
                print("  差异字节 = %d   全部落在 loop_end 字段内 = %s" % (len(diff), not outside))
                if outside:
                    ok = False
                    print("    !! 越界位置: %s" % ["0x%X" % x for x in outside[:10]])

                changed = [i for i in range(min(len(rows_o), len(rows_n)))
                           if rows_o[i]["le"] != rows_n[i]["le"]]
                print("  修复曲目 = %d / %d" % (len(changed), len(rows_n)))

                # margin 检查（按当前文件）
                bad = [r["idx"] for r in rows_n if r["cap"] and (r["cap"] - r["le"]) < FRAME]
                exact = [rows_n[i]["idx"] for i in changed if rows_n[i]["cap"] and
                         (rows_n[i]["cap"] - rows_n[i]["le"]) == FRAME]
                print("  修复后 margin<1024 = %s   修复曲目恰好=1024 = %d/%d"
                      % (bad if bad else "无", len(exact), len(changed)))
                if bad:
                    ok = False

                # 循环区未倒置
                inv = [r["idx"] for r in rows_n if r["le"] <= r["ls"]]
                print("  loop_start < loop_end 全部成立 = %s%s" % (
                    not inv, ("  !! " + str(inv)) if inv else ""))
                if inv:
                    ok = False

                # 其它字段未变
                same = all(
                    (rows_o[i]["align"], rows_o[i]["fact0"], rows_o[i]["dsz"],
                     rows_o[i]["ls"], rows_o[i]["pc"])
                    == (rows_n[i]["align"], rows_n[i]["fact0"], rows_n[i]["dsz"],
                        rows_n[i]["ls"], rows_n[i]["pc"])
                    for i in range(min(len(rows_o), len(rows_n))))
                print("  block_align / fact[0] / data大小 / loop_start / play_count 未变 = %s" % same)
                if not same:
                    ok = False

                # 减少量
                red = [rows_o[i]["le"] - rows_n[i]["le"] for i in changed]
                if red:
                    print("  减少量 = %d ~ %d samples (%.1f ~ %.1f ms)"
                          % (min(red), max(red), min(red) / 48.0, max(red) / 48.0))

                print("  结论 = %s" % ("通过" if ok else "!! 失败"))
            ma.close()
            mb.close()
        if not ok:
            all_ok = False
        print()

    print("=" * 104)
    print("总结: %s" % ("全部验证通过" if all_ok else "存在失败项，需检查"))


if __name__ == "__main__":
    main()
