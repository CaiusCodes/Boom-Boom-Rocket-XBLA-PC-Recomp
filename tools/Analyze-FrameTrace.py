#!/usr/bin/env python3
"""Summarise a BBR_FRAME_TRACE file (see rex/system/interfaces/graphics.h).

Usage: Analyze-FrameTrace.py TRACE.csv [--start S] [--end S] [--json OUT]

Times are seconds from the first guest swap. Reports, for the window:
- game frames (guest VdSwap calls): average FPS, 1% / 0.1% lows (FPS of the
  mean of the slowest 1% / 0.1% frame times), frame-time spread and spikes
- guest and command processor thread busy time per frame (thread cycles)
- presented frames (host Present calls) and how long Present took
- vblank pacing, renderer draws / uploads per frame, blocking waits
"""
import argparse
import json
import statistics
import sys
from collections import defaultdict

EV_VBLANK, EV_GUEST_SWAP, EV_CP_SWAP, EV_PRESENT_BEGIN, EV_PRESENT_END, EV_RENDERER, EV_WAIT, EV_MARK = range(1, 9)
WAIT_NAMES = {1: "renderer slot fence", 2: "output copy fence", 3: "presenter allocator", 4: "UI thread vblank tick"}


def load(path):
    tps = None
    syncs = []
    rows = []
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            line = line.strip()
            if not line:
                continue
            if line.startswith("#"):
                parts = line.split()
                if "ticks_per_second" in parts:
                    tps = int(parts[parts.index("ticks_per_second") + 1])
                if "sync" in parts:
                    syncs.append((int(parts[parts.index("tsc") + 1]), int(parts[parts.index("time") + 1])))
                continue
            if line.startswith("time"):
                continue
            p = line.split(",")
            if len(p) != 5:
                continue
            rows.append((int(p[0]), int(p[1]), int(p[2]), int(p[3]), int(p[4])))
    rows.sort()
    tsc_hz = None
    if len(syncs) >= 2 and tps:
        (t0, q0), (t1, q1) = syncs[0], syncs[-1]
        if q1 > q0:
            tsc_hz = (t1 - t0) / ((q1 - q0) / tps)
    return tps, tsc_hz, rows


def lows(frame_times_ms, fraction):
    if not frame_times_ms:
        return None
    worst = sorted(frame_times_ms, reverse=True)
    n = max(1, int(len(worst) * fraction))
    return 1000.0 / statistics.mean(worst[:n])


def pct(values, q):
    if not values:
        return None
    s = sorted(values)
    i = min(len(s) - 1, max(0, int(round(q * (len(s) - 1)))))
    return s[i]


def summarize(path, start=None, end=None, from_end=None):
    tps, tsc_hz, rows = load(path)
    if not tps or not rows:
        return {"error": "empty trace"}
    first_swap = next((r[0] for r in rows if r[2] == EV_GUEST_SWAP), rows[0][0])

    def sec(t):
        return (t - first_swap) / tps

    if from_end is not None:
        # The last from_end seconds before the last guest swap (a run that
        # ends with the game being closed).
        last_swap = max((r[0] for r in rows if r[2] == EV_GUEST_SWAP), default=rows[-1][0])
        end = sec(last_swap) - 0.5
        start = end - from_end

    window = [r for r in rows if (start is None or sec(r[0]) >= start) and (end is None or sec(r[0]) <= end)]
    by_event = defaultdict(list)
    for r in window:
        by_event[r[2]].append(r)
    out = {"file": path, "window_s": [start, end], "tsc_hz": tsc_hz}

    def intervals_ms(events):
        return [(b[0] - a[0]) * 1000.0 / tps for a, b in zip(events, events[1:])]

    swaps = by_event[EV_GUEST_SWAP]
    if len(swaps) > 2:
        ft = intervals_ms(swaps)
        dur = (swaps[-1][0] - swaps[0][0]) / tps
        med = statistics.median(ft)
        out["game"] = {
            "frames": len(ft),
            "avg_fps": len(ft) / dur,
            "low_1pct_fps": lows(ft, 0.01),
            "low_0_1pct_fps": lows(ft, 0.001),
            "frame_ms_median": med,
            "frame_ms_p99": pct(ft, 0.99),
            "frame_ms_max": max(ft),
            "frame_ms_stdev": statistics.pstdev(ft),
            "spikes_over_1_5x_median": sum(1 for x in ft if x > 1.5 * med),
            "spikes_per_minute": sum(1 for x in ft if x > 1.5 * med) / (dur / 60.0),
        }
        if tsc_hz:
            busy = [(b[3] - a[3]) * 1000.0 / tsc_hz for a, b in zip(swaps, swaps[1:]) if b[1] == a[1]]
            if busy:
                out["game"]["guest_busy_ms_avg"] = statistics.mean(busy)
                out["game"]["guest_busy_ms_p99"] = pct(busy, 0.99)
                out["game"]["guest_thread_load"] = statistics.mean(busy) / statistics.mean(ft)
    cps = by_event[EV_CP_SWAP]
    if len(cps) > 2 and tsc_hz:
        ft = intervals_ms(cps)
        busy = [(b[3] - a[3]) * 1000.0 / tsc_hz for a, b in zip(cps, cps[1:]) if b[1] == a[1]]
        out["command_processor"] = {
            "frames": len(ft),
            "avg_fps": len(ft) / ((cps[-1][0] - cps[0][0]) / tps),
            "busy_ms_avg": statistics.mean(busy) if busy else None,
            "busy_ms_p99": pct(busy, 0.99),
            "thread_load": (statistics.mean(busy) / statistics.mean(ft)) if busy else None,
        }
        # Swap processing (IssueSwap) cost: kMark a=1 right after the swap.
        marks = [r for r in by_event[EV_MARK] if r[3] == 1]
        if marks:
            costs = []
            mi = 0
            for c in cps:
                while mi < len(marks) and marks[mi][0] < c[0]:
                    mi += 1
                if mi < len(marks) and marks[mi][1] == c[1]:
                    costs.append((marks[mi][0] - c[0]) * 1000.0 / tps)
            if costs:
                out["command_processor"]["issue_swap_ms_avg"] = statistics.mean(costs)
                out["command_processor"]["issue_swap_ms_p99"] = pct(costs, 0.99)
        # Latency guest swap -> CP swap.
        lat = []
        ci = 0
        for s in swaps:
            while ci < len(cps) and cps[ci][0] < s[0]:
                ci += 1
            if ci < len(cps):
                lat.append((cps[ci][0] - s[0]) * 1000.0 / tps)
        if lat:
            out["command_processor"]["latency_from_guest_ms_avg"] = statistics.mean(lat)
            out["command_processor"]["latency_from_guest_ms_p99"] = pct(lat, 0.99)
    pe = by_event[EV_PRESENT_END]
    pb = by_event[EV_PRESENT_BEGIN]
    if len(pe) > 2:
        ft = intervals_ms(pe)
        durs = [(e[0] - b[0]) * 1000.0 / tps for b, e in zip(pb, pe) if e[0] >= b[0]]
        threads = defaultdict(int)
        for r in pb:
            threads[(r[1], r[3])] += 1
        out["present"] = {
            "presents": len(ft),
            "avg_per_s": len(ft) / ((pe[-1][0] - pe[0][0]) / tps),
            "interval_ms_median": statistics.median(ft),
            "interval_ms_p99": pct(ft, 0.99),
            "low_1pct_per_s": lows(ft, 0.01),
            "present_call_ms_avg": statistics.mean(durs) if durs else None,
            "present_call_ms_p99": pct(durs, 0.99),
            "ui_thread_presents": sum(v for (t, ui), v in threads.items() if ui == 1),
            "guest_output_thread_presents": sum(v for (t, ui), v in threads.items() if ui == 0),
        }
    vb = by_event[EV_VBLANK]
    if len(vb) > 2:
        ft = intervals_ms(vb)
        out["vblank"] = {
            "count": len(ft),
            "avg_hz": len(ft) / ((vb[-1][0] - vb[0][0]) / tps),
            "interval_ms_median": statistics.median(ft),
            "interval_ms_stdev": statistics.pstdev(ft),
            "interval_ms_p99": pct(ft, 0.99),
            "interval_ms_p1": pct(ft, 0.01),
        }
    rf = by_event[EV_RENDERER]
    if rf:
        out["renderer"] = {
            "draws_per_frame_avg": statistics.mean(r[3] for r in rf),
            "draws_per_frame_max": max(r[3] for r in rf),
            "upload_kb_per_frame_avg": statistics.mean(r[4] for r in rf) / 1024.0,
            "upload_kb_per_frame_max": max(r[4] for r in rf) / 1024.0,
        }
    # WAIT_REG_MEM waits that did not match at once: kMark a = 2 | memory << 8
    # | function << 12 | address << 32, b = microseconds waited.
    wrm = [r for r in by_event[EV_MARK] if (r[3] & 0xFF) == 2]
    if wrm:
        span = (window[-1][0] - window[0][0]) / tps if len(window) > 1 else 1.0
        g = defaultdict(list)
        for r in wrm:
            g[(r[3] >> 32, (r[3] >> 8) & 1, (r[3] >> 12) & 7)].append(r[4])
        out["wait_reg_mem"] = {
            f"{'mem' if m else 'reg'} {addr:08X} f{fn}": {
                "count_per_s": len(v) / span,
                "us_avg": statistics.mean(v),
                "us_p99": pct(v, 0.99),
                "ms_per_s": sum(v) / 1000.0 / span,
            }
            for (addr, m, fn), v in sorted(g.items(), key=lambda kv: -sum(kv[1]))
        }
    # Guest GPU waits slept by src/gpu_wait.cpp: kMark a = 3 | timed_out << 8,
    # b = microseconds slept.
    gw = [r for r in by_event[EV_MARK] if (r[3] & 0xFF) == 3]
    if gw:
        span = (window[-1][0] - window[0][0]) / tps if len(window) > 1 else 1.0
        slept = [r[4] for r in gw]
        out["guest_gpu_wait"] = {
            "sleeps_per_s": len(gw) / span,
            "timeouts_per_s": sum(1 for r in gw if (r[3] >> 8) & 1) / span,
            "us_avg": statistics.mean(slept),
            "us_p99": pct(slept, 0.99),
            "ms_per_s": sum(slept) / 1000.0 / span,
        }
    # Shaders (mark 7) and pipelines (mark 9) created on first use, b = us.
    for mark, label in ((7, "shader_compiles"), (9, "pipeline_creates")):
        cm = [r for r in by_event[EV_MARK] if r[3] == mark]
        if cm:
            out[label] = {
                "count": len(cm),
                "total_ms": sum(r[4] for r in cm) / 1000.0,
                "max_ms": max(r[4] for r in cm) / 1000.0,
                "at_s": [round(sec(r[0]), 2) for r in cm][:40],
            }
    waits = by_event[EV_WAIT]
    if waits:
        span = (window[-1][0] - window[0][0]) / tps if len(window) > 1 else 1.0
        w = defaultdict(list)
        for r in waits:
            w[r[3]].append(r[4] / 1000.0)
        out["waits"] = {
            WAIT_NAMES.get(k, str(k)): {
                "count_per_s": len(v) / span,
                "ms_per_s": sum(v) / span,
                "ms_max": max(v),
            }
            for k, v in w.items()
        }
    return out


def fmt(v):
    if isinstance(v, float):
        return f"{v:.2f}"
    return str(v)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--start", type=float)
    ap.add_argument("--end", type=float)
    ap.add_argument("--from-end", type=float)
    ap.add_argument("--json")
    a = ap.parse_args()
    s = summarize(a.trace, a.start, a.end, a.from_end)
    if a.json:
        with open(a.json, "w") as f:
            json.dump(s, f, indent=1)
    for section, values in s.items():
        if isinstance(values, dict):
            print(f"[{section}]")
            for k, v in values.items():
                if isinstance(v, dict):
                    print(f"  {k}: " + ", ".join(f"{kk}={fmt(vv)}" for kk, vv in v.items()))
                else:
                    print(f"  {k}: {fmt(v)}")
        else:
            print(f"{section}: {fmt(values)}")


if __name__ == "__main__":
    main()
