#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""五作 BGM 循环修复（遥3 Ultimate / 金色琴弦2 ff / 琴弦3 Full Voice / 琴弦3 AnotherSky / 琴弦4）。

规则（在 PCSG00921 曲目 #3 上以 7 组实验确定，边界精确到 1 个采样）：

    margin = (data_size // block_align) * 1024 - loop_end

    margin >= 1024（一个 ATRAC9 superframe）  ->  循环
    margin <  1024                            ->  播一遍后停止

修复：new_loop_end = (loop_end // 1024) * 1024（当 margin < 1024 时等价于 cap - 1024）。
只改 smpl 块里的 loop_end 一个字段，文件大小不变。

默认 dry-run，只读不写；加 --apply 才会改写游戏目录下的 Bgm.dat，并把原始文件备份为
Bgm.dat.orig（若尚不存在）。--skip-tiny 跳过 960 字节的 0.1 秒小音效（循环 99.7 ms -> 80.0 ms）。

依赖：Python 3，仅标准库。

用法：
    python loopfix_five_games.py                      # dry-run，默认 ux0 路径
    python loopfix_five_games.py --apply              # 写入
    python loopfix_five_games.py --apply --skip-tiny  # 跳过小音效
    python loopfix_five_games.py --ux0 D:\\ux0\\app --out D:\\out --apply
"""

import argparse
import hashlib
import io
import os
import shutil
import struct

FRAME = 1024

DEFAULT_GAMES = [("PCSG00992", "遥3 Ultimate"),
                 ("PCSG01124", "金色琴弦2 ff"),
                 ("PCSG01211", "金色琴弦3 Full Voice"),
                 ("PCSG01212", "金色琴弦3 AnotherSky"),
                 ("PCSH00275", "金色琴弦4")]


def default_ux0():
    env = os.environ.get("VITA3K_UX0")
    if env:
        return env
    appdata = os.environ.get("APPDATA", os.path.expanduser("~"))
    return os.path.join(appdata, "Vita3K", "Vita3K", "ux0", "app")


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
    return out


def scan(path):
    """返回带 smpl 块的曲目列表（idx/align/dsz/fact0/ls/le/cap/margin）。"""
    out = []
    with io.open(path, "rb") as f:
        for idx, (base, rs) in enumerate(tracks_of(path)):
            p = 12
            align = dsz = smpl = fact0 = None
            while p + 8 <= rs + 8:
                f.seek(base + p)
                ch = f.read(8)
                if len(ch) < 8:
                    break
                cid = ch[:4]
                csz = struct.unpack_from("<I", ch, 4)[0]
                if cid == b"fmt " and csz >= 16:
                    f.seek(base + p + 8 + 12)
                    align = struct.unpack("<H", f.read(2))[0]
                elif cid == b"fact" and csz >= 4:
                    f.seek(base + p + 8)
                    fact0 = struct.unpack("<I", f.read(4))[0]
                elif cid == b"smpl" and csz >= 60:
                    smpl = base + p + 8
                elif cid == b"data":
                    dsz = csz
                p += 8 + csz + (csz & 1)
            if smpl is None or dsz is None or not align:
                continue
            f.seek(smpl + 0x2C)
            ls, le = struct.unpack("<II", f.read(8))
            out.append(dict(idx=idx, align=align, dsz=dsz, blocks=dsz // align,
                            fact0=fact0, ls=ls, le=le, smpl=smpl,
                            cap=(dsz // align) * FRAME))
    return out


def sha(path):
    h = hashlib.sha256()
    with io.open(path, "rb") as f:
        while True:
            b = f.read(4 << 20)
            if not b:
                break
            h.update(b)
    return h.hexdigest()


def main():
    ap = argparse.ArgumentParser(description="五作 BGM loop_end 修复")
    ap.add_argument("--ux0", default=default_ux0(),
                    help="ux0/app 目录（默认 %%APPDATA%%\\Vita3K\\Vita3K\\ux0\\app 或 $VITA3K_UX0）")
    ap.add_argument("--out", default=os.path.join(os.getcwd(), "loopfix_out"),
                    help="修复后副本输出目录（默认 ./loopfix_out）")
    ap.add_argument("--games", default="",
                    help="逗号分隔的游戏 ID（默认五个：PCSG00992,PCSG01124,PCSG01211,PCSG01212,PCSH00275）")
    ap.add_argument("--apply", action="store_true", help="写入游戏目录（默认 dry-run）")
    ap.add_argument("--skip-tiny", action="store_true", help="跳过 data<=1024 的小音效")
    args = ap.parse_args()

    if args.games:
        wanted = [g.strip() for g in args.games.split(",") if g.strip()]
        known = dict(DEFAULT_GAMES)
        games = [(g, known.get(g, g)) for g in wanted]
    else:
        games = DEFAULT_GAMES

    summary = []
    if args.apply:
        os.makedirs(args.out, exist_ok=True)

    for gid, label in games:
        path = os.path.join(args.ux0, gid, "bgm", "Bgm.dat")
        print("=" * 96)
        print("%s  %s" % (gid, label))
        print("=" * 96)
        if not os.path.exists(path):
            print("  缺失，跳过: %s" % path)
            continue

        rows = scan(path)
        todo = []
        for r in rows:
            margin = r["cap"] - r["le"]
            if margin >= FRAME:
                continue
            # 960 字节单声道条目是 0.1 秒、无限循环的小音效。它们遵循同一规则，但把
            # 99.7 ms 缩短到 80.0 ms 会改变极短循环的听感，因此允许用 --skip-tiny
            # 排除它们而不影响其它曲目。
            if args.skip_tiny and r["dsz"] <= 1024:
                continue
            new = (r["le"] // FRAME) * FRAME
            if new <= r["ls"]:
                print("  !! #%d 修正后 loop_start=%d >= new_end=%d，跳过" % (r["idx"], r["ls"], new))
                continue
            todo.append((r, new, margin))

        print("  有 smpl 曲目 = %d   需修正 = %d" % (len(rows), len(todo)))
        if not todo:
            print("  无需修改")
            print()
            continue

        byalign = {}
        for r, new, m in todo:
            byalign[r["align"]] = byalign.get(r["align"], 0) + 1
        print("  按 block_align: %s" % byalign)
        print()
        print("    %-4s %-11s %-11s %-8s %-9s %-6s %s" % (
            "idx", "原 loop_end", "新 loop_end", "原余量", "loop_start", "%1024", "减少"))
        for r, new, m in todo[:5]:
            print("    %-4d %-11d %-11d %-8d %-9d %-6d %d"
                  % (r["idx"], r["le"], new, m, r["ls"], r["le"] % FRAME, r["le"] - new))
        if len(todo) > 5:
            print("    ...（共 %d 首）" % len(todo))
        print()

        before = sha(path)
        orig_copy = os.path.join(os.path.dirname(path), "Bgm.dat.orig")
        out_copy = os.path.join(args.out, "%s_Bgm.dat.loopfixed" % gid)

        if args.apply:
            if not os.path.exists(orig_copy):
                shutil.copy2(path, orig_copy)
                ok = sha(orig_copy) == before
                print("  原始备份 -> Bgm.dat.orig  (%s)" % ("校验一致" if ok else "!! 校验不符"))
            else:
                print("  原始备份已存在: Bgm.dat.orig")

            with io.open(path, "r+b") as f:
                for r, new, m in todo:
                    f.seek(r["smpl"] + 0x30)
                    f.write(struct.pack("<I", new))
                f.flush()
                os.fsync(f.fileno())

            after = sha(path)
            size_ok = os.path.getsize(path) == os.path.getsize(orig_copy)

            # 复核：重新扫描，所有纳入本次修复的曲目 margin 应 >= 1024
            rows2 = scan(path)
            bad = [r["idx"] for r in rows2
                   if r["cap"] - r["le"] < FRAME
                   and not (args.skip_tiny and r["dsz"] <= 1024)]
            print("  已应用修改")
            print("  修改前 SHA = %s" % before)
            print("  修改后 SHA = %s" % after)
            print("  大小不变   = %s" % size_ok)
            print("  重新扫描后仍 margin<1024 的曲目 = %s" % (bad if bad else "无"))

            ndiff = 0
            with io.open(orig_copy, "rb") as fa, io.open(path, "rb") as fb:
                while True:
                    a = fa.read(4 << 20)
                    b = fb.read(4 << 20)
                    if not a and not b:
                        break
                    ndiff += sum(1 for x, y in zip(a, b) if x != y)
            print("  差异字节数 = %d （预期 ≤ %d = %d 首 × 4 字节）" % (ndiff, len(todo) * 4, len(todo)))

            shutil.copy2(path, out_copy)
            print("  输出副本   -> %s" % out_copy)
            summary.append((gid, label, len(rows), len(todo), ndiff, before, after, True))
        else:
            print("  原始 SHA = %s" % before)
            print("  [dry-run] 未写入")
            summary.append((gid, label, len(rows), len(todo), None, before, None, False))
        print()

    print("=" * 96)
    print("汇总")
    print("=" * 96)
    print("  %-10s %-24s %-6s %-6s %s" % ("ID", "游戏", "可循环", "需修正", "状态"))
    for s in summary:
        print("  %-10s %-24s %-6d %-6d %s" % (s[0], s[1][:24], s[2], s[3],
                                              "已应用" if s[7] else "dry-run"))
    print()
    print("  合计需修正 = %d 首" % sum(s[3] for s in summary))
    if not args.apply:
        print()
        print("  这是 dry-run。确认无误后加 --apply 执行。")


if __name__ == "__main__":
    main()
