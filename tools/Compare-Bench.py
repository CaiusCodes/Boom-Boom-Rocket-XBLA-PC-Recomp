#!/usr/bin/env python3
"""Markdown before/after table from two sets of benchmark JSON files.

Usage: Compare-Bench.py BEFORE_DIR BEFORE_PREFIX AFTER_DIR AFTER_PREFIX [--cases a,b,...]

Pairs BEFORE_DIR/BEFORE_PREFIX-<case>.json with AFTER_DIR/AFTER_PREFIX-<case>.json
(written by Run-FrameBench.ps1 / Run-SongBench.ps1) and prints one row per case.
"""
import argparse
import glob
import json
import os


def load(path):
    with open(path, encoding="utf-8-sig") as f:
        return json.load(f)


def get(d, *keys):
    for k in keys:
        if not isinstance(d, dict) or k not in d or d[k] is None:
            return None
        d = d[k]
    return d


def f1(v, nd=1):
    return "-" if v is None else f"{v:.{nd}f}"


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("before_dir")
    ap.add_argument("before_prefix")
    ap.add_argument("after_dir")
    ap.add_argument("after_prefix")
    ap.add_argument("--cases")
    a = ap.parse_args()
    cases = []
    for p in sorted(glob.glob(os.path.join(a.before_dir, a.before_prefix + "-*.json"))):
        case = os.path.basename(p)[len(a.before_prefix) + 1 : -5]
        if os.path.exists(os.path.join(a.after_dir, f"{a.after_prefix}-{case}.json")):
            cases.append(case)
    if a.cases:
        wanted = a.cases.split(",")
        cases = [c for c in wanted if c in cases]
    print("| Case | FPS | 1% low | 0.1% low | p99 frame ms | Presents/s | CPU cores | GPU % | Game thread ms/frame | CP thread ms/frame |")
    print("|---|---|---|---|---|---|---|---|---|---|")
    for c in cases:
        b = load(os.path.join(a.before_dir, f"{a.before_prefix}-{c}.json"))
        n = load(os.path.join(a.after_dir, f"{a.after_prefix}-{c}.json"))

        def pair(*keys, nd=1):
            return f"{f1(get(b, *keys), nd)} → {f1(get(n, *keys), nd)}"

        print(
            f"| {c} | {pair('trace', 'game', 'avg_fps')} | {pair('trace', 'game', 'low_1pct_fps')} | "
            f"{pair('trace', 'game', 'low_0_1pct_fps')} | {pair('trace', 'game', 'frame_ms_p99', nd=2)} | "
            f"{pair('trace', 'present', 'avg_per_s')} | {pair('cpu_cores_used', nd=2)} | {pair('gpu_3d_percent')} | "
            f"{pair('trace', 'game', 'guest_busy_ms_avg', nd=2)} | {pair('trace', 'command_processor', 'busy_ms_avg', nd=2)} |"
        )


if __name__ == "__main__":
    main()
