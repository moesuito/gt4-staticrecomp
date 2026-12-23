"""What the course items' larger rectangles cost inside CoreGS 2.0 (docs/COREGS3-COURSE-CUTOVER.md section 9).

usage: course_rect_cost.py <run off> <run on>            counters of the two logs that differ, and the ones that must not
       course_rect_cost.py --batches <run off> <run on>  the batches of a GT4_CORE2_BATCH_TRACE_AT VBlank, pair by pair
Runs are folders under build/evidence.
"""
import re
import sys
from pathlib import Path

root = Path(__file__).resolve().parents[2] / "build" / "evidence"
batches = sys.argv[1] == "--batches"
texts = [(root / name / "log.txt").read_text(encoding="utf-8", errors="replace") for name in sys.argv[-2:]]

if batches:
    pattern = re.compile(r"\[core2\] batch (frame=\S+ z=\S+ tex=\S+) from=\S+ rect=(-?\d+),(-?\d+),(-?\d+),(-?\d+) prims=(\d+)")
    lists = [pattern.findall(text) for text in texts]
    print(f"batches {len(lists[0])} and {len(lists[1])}")
    larger = same = other = 0
    area = [0, 0]
    worst = 0
    for a, b in zip(*lists):
        if a[0] != b[0]:
            other += 1
            continue
        ra, rb = [int(v) for v in a[1:5]], [int(v) for v in b[1:5]]
        if ra == rb:
            same += 1
            continue
        larger += 1
        for side, r in enumerate((ra, rb)):
            area[side] += (r[2] - r[0] + 1) * (r[3] - r[1] + 1)
        worst = max(worst, ra[0] - rb[0], ra[1] - rb[1], rb[2] - ra[2], rb[3] - ra[3])
    print(f"same rectangle {same}, other {larger} (area {area[0]} -> {area[1]}, at most {worst} pixels on a side), out of step {other}")
    sys.exit(0)

wanted = re.compile(r"\b([a-z_]*(?:readback|target|download|dirty|patch|store|material|clut|decode|batch|texture)[a-z_]*)=(\d+)\b")
totals = []
for text in texts:
    sums = {}
    for line in text.splitlines():
        if line.startswith("[core2]") and " batch " not in line:
            for key, value in wanted.findall(line):
                sums.setdefault(key, []).append(int(value))
    totals.append({key: (len(v), v[-1], sum(v)) for key, v in sums.items()})
equal = [key for key in totals[0] if totals[0][key] == totals[1].get(key)]
print(f"{len(equal)} counters equal: {' '.join(sorted(equal))}")
for key in sorted(set(totals[0]) - set(equal)):
    print(f"  {key}: last {totals[0][key][1]} -> {totals[1].get(key, (0, 0, 0))[1]}, sum of the reports {totals[0][key][2]} -> {totals[1].get(key, (0, 0, 0))[2]}")
