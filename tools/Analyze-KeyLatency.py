#!/usr/bin/env python3
"""Key latency from a keylat.exe log and a BBR_FRAME_TRACE of the same run.

Usage: Analyze-KeyLatency.py TRACE.csv KEYLAT.csv [--json OUT]

Both files use QueryPerformanceCounter ticks. For every key press keylat sent:
- window: SendInput -> the game's UI thread handled the key (trace mark 4)
- poll:   SendInput -> the game first read the pressed button (trace mark 5)
- swap:   SendInput -> the guest frame that read it was handed to the GPU
          (next guest VdSwap after the poll)
- shown:  SendInput -> the next Present that finished after that frame
          reached the command processor (first frame with the reaction)
"""
import argparse
import bisect
import json
import statistics

EV_GUEST_SWAP, EV_CP_SWAP, EV_PRESENT_END, EV_MARK = 2, 3, 5, 8


def load_trace(path):
    tps = None
    rows = []
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("#"):
                parts = line.split()
                if "ticks_per_second" in parts:
                    tps = int(parts[parts.index("ticks_per_second") + 1])
                continue
            p = line.strip().split(",")
            if len(p) != 5 or p[0] == "time":
                continue
            rows.append(tuple(int(x) for x in p))
    rows.sort()
    return tps, rows


def load_keys(path):
    tps = None
    downs = []
    with open(path) as f:
        for line in f:
            if line.startswith("#"):
                parts = line.split()
                tps = int(parts[parts.index("ticks_per_second") + 1])
                continue
            if line.startswith("qpc"):
                continue
            p = line.strip().split(",")
            if len(p) >= 2:
                downs.append(int(p[0]))
    return tps, downs


def stats(values):
    if not values:
        return None
    s = sorted(values)
    return {
        "n": len(s),
        "avg_ms": statistics.mean(s),
        "median_ms": s[len(s) // 2],
        "p95_ms": s[min(len(s) - 1, int(0.95 * (len(s) - 1)))],
        "max_ms": s[-1],
        "min_ms": s[0],
        "stdev_ms": statistics.pstdev(s),
    }


def first_after(times, t):
    i = bisect.bisect_left(times, t)
    return times[i] if i < len(times) else None


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("keylat")
    ap.add_argument("--json")
    a = ap.parse_args()
    tps, rows = load_trace(a.trace)
    ktps, downs = load_keys(a.keylat)
    if not tps or tps != ktps:
        raise SystemExit("trace and keylat use different clocks")
    to_ms = 1000.0 / tps
    window = [r[0] for r in rows if r[2] == EV_MARK and r[3] == 4]
    polls = [r[0] for r in rows if r[2] == EV_MARK and r[3] == 5 and r[4] != 0]
    swaps = [r[0] for r in rows if r[2] == EV_GUEST_SWAP]
    cp = [r[0] for r in rows if r[2] == EV_CP_SWAP]
    shown = [r[0] for r in rows if r[2] == EV_PRESENT_END]
    res = {"window": [], "poll": [], "swap": [], "shown": []}
    missed = 0
    limit = 0.25 * tps
    for t in downs:
        w = first_after(window, t)
        if w is None or w - t > limit:
            missed += 1
            continue
        res["window"].append((w - t) * to_ms)
        pl = first_after(polls, w)
        if pl is None or pl - t > limit:
            continue
        res["poll"].append((pl - t) * to_ms)
        sw = first_after(swaps, pl)
        if sw is None:
            continue
        res["swap"].append((sw - t) * to_ms)
        c = first_after(cp, sw)
        if c is None:
            continue
        sh = first_after(shown, c)
        if sh is not None and sh - t < limit:
            res["shown"].append((sh - t) * to_ms)
    out = {"presses": len(downs), "not_seen": missed}
    out.update({k: stats(v) for k, v in res.items()})
    if a.json:
        with open(a.json, "w") as f:
            json.dump(out, f, indent=1)
    print(f"presses {out['presses']}, not seen {missed}")
    for k in ("window", "poll", "swap", "shown"):
        s = out[k]
        if s:
            print(f"  {k:6s}: avg {s['avg_ms']:.2f} ms, median {s['median_ms']:.2f}, p95 {s['p95_ms']:.2f}, "
                  f"max {s['max_ms']:.2f}, stdev {s['stdev_ms']:.2f} (n={s['n']})")


if __name__ == "__main__":
    main()
