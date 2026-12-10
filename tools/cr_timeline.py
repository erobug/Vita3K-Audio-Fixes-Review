#!/usr/bin/env python
# -*- coding: utf-8 -*-
r"""CodeRabbit 审查轮次 vs 我方修复时间线。

为什么需要这个脚本
==================
2026-12-10 犯过一次真实的误读：在本地时间 18:5x 读到 38 条 CodeRabbit 意见，
以为是「新出现、需要马上改」的意见，于是开始逐条分析、派子代理核验。

实际时间线完全不同：

    CodeRabbit 最新一轮审查提交于本地 12-10 08:39 / 08:44
    它审的是 head  30056a51 (A, 本地 07:15) 和 d524d5c2 (C, 本地 07:19)
    而我们在那之后已经提交了 A8 (本地 08:54) 和 C27..C31 (C31 本地 18:12)

也就是说那 38 条意见属于**已被后续提交覆盖的旧轮次**，不是新任务。
误读的代价是：重复分析已经修好的问题，并把时间浪费在无效核验上。

根本原因：PR 上的 `review_comments` 总数不携带时间信息，
它只说明「历史上共留下多少条」，不说明「最近一轮针对哪个提交」。
两者混在一起看，就会把积压的旧意见当成新意见。

正确做法
========
**先按 `reviews` 的 `commit_id` 分组，再看该 head 的提交时间与本地当前时间的关系。**

一条意见是否「新」的判据不是它的条数，而是：
    审查所针对的 head  ==  当前分支 head  ？
只有相等，这一轮才是在审最新代码，意见才值得立刻处理。
不相等时，正确的动作是：
  1. 把该轮 head 与当前 head 之间的提交列出来（`git log <审的head>..<当前head>`）；
  2. 判断那些提交是否已经覆盖了这些意见；
  3. 只对**仍然存在**的条目动手。

用法
====
    python _cr_timeline.py                # 用缓存 JSON，不联网
    python _cr_timeline.py --fetch        # 先联网刷新再显示

依赖 C:\Users\28940\WorkBuddy 下的 _rev_<n>.json 与 _cr_<n>.json，
由 `--fetch` 用 curl + 代理 127.0.0.1:7890 拉取。
"""
import io
import json
import os
import subprocess
import sys
from datetime import datetime, timedelta, timezone

REPO = r"F:\Github\Vita3K"
PROXY = "http://127.0.0.1:7890"

# 缓存 JSON 的落地目录：优先环境变量，其次当前工作目录，最后脚本所在目录。
# 放在仓库外更好 —— 这些是抓取快照，不该进版本库。
WORKDIR = os.environ.get("CR_CACHE_DIR") or os.getcwd()

# PR 号 -> 分支，用来判断「审的 head 是否就是当前 head」
PRS = [
    (4577, "A", "pr-a-aac"),
    (4576, "C", "pr-c-ngs"),
]

LOCAL = timezone(timedelta(hours=8))


def fetch(pr, kind, dest):
    """拉取一个 API 端点。kind 是 'reviews' 或 'comments'。"""
    url = "https://api.github.com/repos/Vita3K/Vita3K/pulls/%d/%s?per_page=100" % (pr, kind)
    with open(dest, "wb") as fh:
        rc = subprocess.call(["curl", "-s", "--proxy", PROXY, url], stdout=fh)
    return rc == 0 and os.path.getsize(dest) > 2


def local_time(utc_iso):
    """'2026-12-10T00:39:44Z' -> '12-10 08:39'（本机 UTC+8）。"""
    dt = datetime.strptime(utc_iso, "%Y-%m-%dT%H:%M:%SZ").replace(tzinfo=timezone.utc)
    return dt.astimezone(LOCAL).strftime("%m-%d %H:%M")


def commit_time(sha):
    """提交的作者时间（%ci 已带原时区），裁成 'MM-DD HH:MM'。"""
    try:
        out = subprocess.check_output(
            ["git", "-C", REPO, "log", "-1", "--format=%ci", sha],
            text=True, stderr=subprocess.DEVNULL,
        ).strip()
        return out[5:16]
    except Exception:
        return "?"


def head_of(branch):
    try:
        return subprocess.check_output(
            ["git", "-C", REPO, "rev-parse", "--short", branch],
            text=True, stderr=subprocess.DEVNULL,
        ).strip()
    except Exception:
        return "?"


def main():
    do_fetch = "--fetch" in sys.argv
    for pr, tag, branch in PRS:
        rev_file = os.path.join(WORKDIR, "_rev_%d.json" % pr)
        com_file = os.path.join(WORKDIR, "_cr_%d.json" % pr)
        if do_fetch:
            fetch(pr, "reviews", rev_file)
            fetch(pr, "comments", com_file)
        if not os.path.exists(rev_file):
            print("PR #%d: 缺 %s，先跑 --fetch" % (pr, rev_file))
            continue

        reviews = json.load(io.open(rev_file, encoding="utf-8"))
        comments = json.load(io.open(com_file, encoding="utf-8")) if os.path.exists(com_file) else []
        head = head_of(branch)

        print("\n" + "=" * 78)
        print("PR #%d (%s)   当前分支 %s head = %s" % (pr, tag, branch, head))
        print("=" * 78)

        # 行内意见按 review id 分组，才能说清「这一轮留了几条」
        per_review = {}
        for c in comments:
            per_review.setdefault(c.get("pull_request_review_id"), []).append(c)

        stale_rounds = []
        for r in reviews:
            sha = (r.get("commit_id") or "")[:8]
            when = local_time(r["submitted_at"])
            cnt = len(per_review.get(r["id"], []))
            current = (sha == head)
            mark = "→ 审的就是当前 head" if current else "→ 审的是旧 head"
            print("  %s  %s  head=%s (%s)  %2d 条  %s" % (when, "●" if current else "○", sha, commit_time(sha), cnt, mark))
            if not current:
                stale_rounds.append((sha, when, cnt))

        if not reviews:
            print("  （还没有任何审查轮次）")
            continue

        last = reviews[-1]
        last_sha = (last.get("commit_id") or "")[:8]
        print("")
        if last_sha == head:
            print("  判定：最近一轮审的就是当前 head。这些意见值得立刻逐条处理。")
        else:
            print("  判定：最近一轮（%s）审的是 %s，**不是**当前 head %s。" % (local_time(last["submitted_at"]), last_sha, head))
            print("        先看下面这些提交是否已经覆盖了那一轮的意见，不要直接当新任务处理。")
            try:
                log = subprocess.check_output(
                    ["git", "-C", REPO, "log", "--oneline", "%s..%s" % (last_sha, branch)],
                    text=True, stderr=subprocess.DEVNULL,
                ).strip()
                if log:
                    print("\n        %s 之后本分支新增的提交：" % last_sha)
                    for line in log.splitlines():
                        print("          " + line)
                else:
                    print("\n        （没有任何新增提交——那么这一轮意见就是针对当前代码的）")
            except Exception:
                print("        （git log 失败，检查 %s 和分支名）" % REPO)

        total_open = sum(1 for c in comments if "Addressed in commits" not in (c.get("body") or ""))
        print("\n  历史上共 %d 条行内意见，其中未被标记 Addressed 的 %d 条。" % (len(comments), total_open))
        print("  注意：`Addressed in commits` 标记反映的是**当时**的状态，")
        print("        跨轮次后要以代码为准，不要只信标记。")


if __name__ == "__main__":
    main()
