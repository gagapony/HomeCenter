#!/usr/bin/env python3
"""Summarize steady-state panel flips from the last uninterrupted mode.

adb shell 'tail -300 /tmp/homectl.log' | python3 scripts/frame_stats.py
"""
import re
import sys
from collections import deque

pattern = re.compile(r'\[drm\] period=(\d+)us div=(\d+) gaps=1:(\d+) 2:(\d+) 3:(\d+) 4\+:(\d+)')
samples = deque(maxlen=60)
mode = None
skip = 2
for line in sys.stdin:
    if '[selftest] on' in line:
        mode = None
        samples.clear()
    match = pattern.search(line)
    if not match:
        continue
    period, divisor, *counts = map(int, match.groups())
    if mode != divisor:
        mode = divisor
        samples.clear()
        skip = 2
    if skip:
        skip -= 1
    elif period:
        samples.append((period, counts))

if not samples:
    sys.exit('Need at least three DRM reports in one mode.')
hist = [sum(row[i] for _, row in samples) for i in range(4)]
total = sum(hist)
if not total:
    sys.exit('No flips in sample.')
elapsed = sum(us * sum(i * n for i, n in enumerate(row, 1)) for us, row in samples)
print(f'div={mode} reports={len(samples)} flips={total} gaps[1,2,3,4+]={hist}')
# A 4+ bucket gives only a lower bound on elapsed time.
print(f'FPS{"<=" if hist[3] else "="}{total * 1e6 / elapsed:.2f}')
if mode in (1, 2):
    print(f'on-cadence={100 * hist[mode - 1] / total:.2f}%')
