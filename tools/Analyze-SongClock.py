#!/usr/bin/env python3
"""Song clock audit from a BBR_FRAME_TRACE file (trace mark 6, src/song_clock.cpp).

Usage: Analyze-SongClock.py TRACE.csv [--json OUT]

Once per game frame the song clock hook records the raw audio position the
game read and the smoothed position it was given (samples). For the longest
stretch of continuous playback this reports:
- speed: smoothed song time against the PC clock (1.0000 = real time)
- drift: smoothed minus raw position over the stretch (bounded = no drift)
- step error: per frame, how far the song clock's step differs from the real
  time that passed (what makes arrows judder), for raw and smoothed
"""
import argparse
import json
import statistics


def load(path):
    tps = None
    marks = []
    with open(path, "r", encoding="utf-8", errors="replace") as f:
        for line in f:
            if line.startswith("#"):
                parts = line.split()
                if "ticks_per_second" in parts:
                    tps = int(parts[parts.index("ticks_per_second") + 1])
                continue
            p = line.strip().split(",")
            if len(p) != 5 or p[0] == "time" or p[2] != "8":
                continue
            a = int(p[3])
            if a & 0xFF != 6:
                continue
            b = int(p[4])
            marks.append((int(p[0]), (a >> 8) & 0xFFFFFF, b >> 32, b & 0xFFFFFFFF))
    marks.sort()
    return tps, marks


def segments(marks, tps):
    # A new stretch starts when the song changes (sample rate), the clock goes
    # back, or the music falls more than 50 ms behind real time since the
    # stretch began (a failed song winding down, a pause). The audio clock
    # itself drifts from the PC clock by well under 1 ms in a minute.
    seg = []
    for m in marks:
        if seg:
            p, s = seg[-1], seg[0]
            lag = (m[0] - s[0]) / tps - (m[2] - s[2]) / m[1]
            if m[3] < p[3] or m[1] != p[1] or abs(lag) > 0.05:
                yield seg
                seg = []
        seg.append(m)
    if seg:
        yield seg


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("trace")
    ap.add_argument("--json")
    a = ap.parse_args()
    tps, marks = load(a.trace)
    if not marks:
        raise SystemExit("no song clock marks (song not playing, or an older build)")
    seg = max(segments(marks, tps), key=len)
    # Skip the first second: song start-up.
    rate = seg[0][1]
    t0 = seg[0][0]
    seg = [m for m in seg if (m[0] - t0) / tps > 1.0]
    if len(seg) < 10:
        raise SystemExit("too little continuous playback")
    t = [(m[0] - t0) / tps for m in seg]
    est = [m[3] / rate for m in seg]
    raw = [m[2] / rate for m in seg]
    n = len(t)
    mt, me = statistics.mean(t), statistics.mean(est)
    slope = sum((x - mt) * (y - me) for x, y in zip(t, est)) / sum((x - mt) ** 2 for x in t)
    resid = [(y - (me + slope * (x - mt))) * 1000 for x, y in zip(t, est)]
    off = [(e - r) * 1000 for e, r in zip(est, raw)]
    third = max(1, n // 3)
    step_est = [((est[i] - est[i - 1]) - (t[i] - t[i - 1])) * 1000 for i in range(1, n)]
    step_raw = [((raw[i] - raw[i - 1]) - (t[i] - t[i - 1])) * 1000 for i in range(1, n)]
    frame_ms = [(t[i] - t[i - 1]) * 1000 for i in range(1, n)]
    out = {
        "frames": n,
        "seconds": t[-1] - t[0],
        "sample_rate": rate,
        "frame_ms_median": statistics.median(frame_ms),
        "speed": slope,
        "fit_residual_ms_stdev": statistics.pstdev(resid),
        "fit_residual_ms_max": max(abs(x) for x in resid),
        "smoothed_minus_raw_ms_first_third": statistics.mean(off[:third]),
        "smoothed_minus_raw_ms_last_third": statistics.mean(off[-third:]),
        "step_error_ms_stdev_smoothed": statistics.pstdev(step_est),
        "step_error_ms_max_smoothed": max(abs(x) for x in step_est),
        "step_error_ms_stdev_raw": statistics.pstdev(step_raw),
        "step_error_ms_max_raw": max(abs(x) for x in step_raw),
    }
    if a.json:
        with open(a.json, "w") as f:
            json.dump(out, f, indent=1)
    for k, v in out.items():
        print(f"  {k}: {v:.5f}" if isinstance(v, float) else f"  {k}: {v}")


if __name__ == "__main__":
    main()
