#!/usr/bin/env python3
"""Recompute every number quoted in docs/hardware-ab/results-r1.md.

    python analyse-ab-logs.py docs/hardware-ab/logs/A.log docs/hardware-ab/logs/B.log

The point is that the report should be checkable rather than trusted. Everything the
result depends on -- the decoder build, the sample-rate path, whether the resampler
ever resampled, whether a stream ever stalled, and how the two runs compare session by
session -- is derived here from the logs and nothing else.

Notes on the model, because two of them are easy to get wrong:

  * A "session" is not a stream pointer. The decoder is freed between dialogue lines and
    the address is reused, so grouping by `stream=` merges unrelated decoders and makes
    progress appear to go backwards. Sessions are split where the pointer changes or
    where progress resets, which is what actually marks a new decoder.

  * The trace is sampled: the first 1000 lines of a session are written verbatim, then
    every 32nd progress. Any session reaching progress > 1000 therefore has gaps, and the
    totals would be lower bounds. `sampling_caveat` reports this instead of hiding it.
"""

import re
import sys

RECV = re.compile(
    r"\[(\d+):(\d+):([\d.]+)\].*AAC recv: stream=(\d+) produced=(\d+) fits=(\d+) "
    r"frames=(\d+) consumed=(\d+) feedable=(\d+) progress=(\d+) delay=(-?\d+) drainable=(\d+)"
)
STREAM = re.compile(
    r"AAC stream: declared (\d+) Hz / (\d+) ch, decoder reports (\d+) Hz / (\d+) ch, "
    r"(\d+) samples/frame"
)
BUILD = re.compile(r"Vita3K v(.+?)\s*$")


def parse(path):
    info = {"path": path, "build": None, "streams": [], "recv": [], "failures": 0}
    with open(path, encoding="utf-8", errors="replace") as fh:
        for line in fh:
            if info["build"] is None:
                m = BUILD.search(line)
                if m:
                    info["build"] = m.group(1)
            if "AAC resample failed" in line:
                info["failures"] += 1
            m = STREAM.search(line)
            if m:
                info["streams"].append(tuple(int(g) for g in m.groups()))
                continue
            m = RECV.search(line)
            if m:
                g = m.groups()
                t = int(g[0]) * 3600 + int(g[1]) * 60 + float(g[2])
                info["recv"].append(
                    dict(
                        t=t,
                        stream=int(g[3]),
                        produced=int(g[4]),
                        fits=int(g[5]),
                        frames=int(g[6]),
                        consumed=int(g[7]),
                        feedable=int(g[8]),
                        progress=int(g[9]),
                        delay=int(g[10]),
                        drainable=int(g[11]),
                    )
                )
    return info


def sessions(recv):
    out = []
    cur = None
    for r in recv:
        if cur is None or r["stream"] != cur["stream"] or r["progress"] <= cur["progress"]:
            cur = dict(
                stream=r["stream"], t0=r["t"], t1=r["t"], calls=0, produced=0,
                progress=0, gaps=[], prev_t=None,
            )
            out.append(cur)
        if cur["prev_t"] is not None:
            cur["gaps"].append(r["t"] - cur["prev_t"])
        cur["prev_t"] = r["t"]
        cur["t1"] = r["t"]
        cur["calls"] += 1
        cur["produced"] += r["produced"]
        cur["progress"] = r["progress"]
    return out


def report(info, sessions_out):
    recv = info["recv"]
    print(f"=== {info['path']} ===")
    print(f"  build                 {info['build']}")
    print(f"  AAC stream lines      {len(info['streams'])}")
    print(f"  AAC recv lines        {len(recv)}")
    print(f"  resample failures     {info['failures']}")

    if info["streams"]:
        uniq = sorted(set(info["streams"]))
        print("  stream configurations:")
        for s in uniq:
            n = info["streams"].count(s)
            print(f"    {n:>3}x  declared {s[0]} Hz / {s[1]} ch -> decoder {s[2]} Hz / {s[3]} ch, "
                  f"{s[4]} samples/frame")

    if recv:
        for field in ("produced", "frames", "fits", "delay", "drainable"):
            vals = {}
            for r in recv:
                vals[r[field]] = vals.get(r[field], 0) + 1
            shown = ", ".join(f"{k}x{n}" for k, n in sorted(vals.items(), key=lambda kv: -kv[1])[:4])
            print(f"  {field:<20} {shown}")

        same = all(r["produced"] == r["frames"] == r["fits"] for r in recv)
        print(f"  produced==frames==fits on every call   {same}")
        print(f"  calls with delay > 0                   {sum(1 for r in recv if r['delay'] > 0)}")
        print(f"  calls with drainable == 1              {sum(1 for r in recv if r['drainable'])}")

    print(f"  sessions              {len(sessions_out)}")
    print(f"    {'#':>3} {'calls':>6} {'samples':>9} {'dur s':>7} {'samples/s':>10} "
          f"{'max gap':>8} {'gap>1s':>7}")
    stalls = 0
    for i, s in enumerate(sessions_out, 1):
        dur = max(s["t1"] - s["t0"], 1e-9)
        mx = max(s["gaps"]) if s["gaps"] else 0.0
        big = sum(1 for g in s["gaps"] if g > 1.0)
        if mx > 2.0:
            stalls += 1
        print(f"    {i:>3} {s['calls']:>6} {s['produced']:>9} {dur:>7.2f} "
              f"{s['produced'] / dur:>10.0f} {mx:>8.3f} {big:>7}")
    print(f"  sessions judged stalled (max gap > 2 s)   {stalls}")
    print(f"  sampling_caveat       "
          f"{'YES - some session passed progress 1000, totals are lower bounds' if any(s['progress'] > 1000 for s in sessions_out) else 'no - every session was logged call by call'}")
    print()


def compare(a, b, sa, sb):
    print("=== session-by-session comparison ===")
    print(f"  {'#':>3} {'A calls/samples/dur':>26} {'B calls/samples/dur':>26}  same")
    same_count = 0
    for i in range(max(len(sa), len(sb))):
        if i < len(sa) and i < len(sb):
            x, y = sa[i], sb[i]
            dx, dy = max(x["t1"] - x["t0"], 1e-9), max(y["t1"] - y["t0"], 1e-9)
            same = x["calls"] == y["calls"] and x["produced"] == y["produced"]
            same_count += same
            print(f"  {i + 1:>3} {x['calls']:>6}/{x['produced']:>8}/{dx:>6.2f} "
                  f"{y['calls']:>9}/{y['produced']:>8}/{dy:>6.2f}  {'YES' if same else 'no'}")
        elif i < len(sa):
            x = sa[i]
            print(f"  {i + 1:>3} {x['calls']:>6}/{x['produced']:>8}/{x['t1'] - x['t0']:>6.2f} "
                  f"{'-':>26}  A only")
        else:
            y = sb[i]
            print(f"  {i + 1:>3} {'-':>26} "
                  f"{y['calls']:>9}/{y['produced']:>8}/{y['t1'] - y['t0']:>6.2f}  B only")
    print(f"  sessions identical in calls and samples: {same_count}")
    print()


def main(argv):
    if len(argv) not in (2, 3):
        print(__doc__)
        return 2
    infos = [parse(p) for p in argv[1:]]
    sess = []
    for info in infos:
        s = sessions(info["recv"])
        sess.append(s)
        report(info, s)
    if len(infos) == 2:
        compare(infos[0], infos[1], sess[0], sess[1])
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
