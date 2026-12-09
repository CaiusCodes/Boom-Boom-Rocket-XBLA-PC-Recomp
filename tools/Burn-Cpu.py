#!/usr/bin/env python3
"""Background CPU load for frame rate tests: Burn-Cpu.py PROCESSES SECONDS.

Busy-loops PROCESSES processes at normal priority for SECONDS, like a compile
or another program keeping every core busy. The audit used 16 (every thread of
a Ryzen 7 7700X) and 8 (half) while measuring the game (OVERNIGHT-AUDIT-REPORT.md,
section 6). Every process stops by itself at the deadline.
"""
import multiprocessing as mp
import sys
import time


def spin(deadline):
    x = 0
    while time.time() < deadline:
        for _ in range(10000):
            x += 1


if __name__ == "__main__":
    n = int(sys.argv[1])
    secs = float(sys.argv[2])
    deadline = time.time() + secs
    procs = [mp.Process(target=spin, args=(deadline,)) for _ in range(n)]
    for p in procs:
        p.start()
    for p in procs:
        p.join(secs + 10)
        if p.is_alive():
            p.terminate()
