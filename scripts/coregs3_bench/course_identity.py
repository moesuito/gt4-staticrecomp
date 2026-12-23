"""Everything two bench runs must share: frames, race clock, simulation digest, state dump and cycles (course-identity.sh).

usage: course_identity.py <folder A> <folder B>
Frames are compared as files first and as pixels only when the bytes differ. B's identical frames are deleted, because a set
at 3x is gigabytes; A keeps its own. Exit code 1 on any difference, and when a run left nothing to compare.
"""
import csv
import re
import sys
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import numpy as np

a_dir, b_dir = Path(sys.argv[1]), Path(sys.argv[2])
wrong = []


def pixels(path):
    data = path.read_bytes()
    header = re.match(rb"P6\s+(\d+)\s+(\d+)\s+255\s", data)
    width, height = int(header[1]), int(header[2])
    return np.frombuffer(data, np.uint8, offset=header.end()).reshape(height, width, 3).astype(np.int16)


def compare(frame):
    other = b_dir / "frames" / frame.name
    if not other.exists():
        return f"{frame.name} missing"
    if frame.read_bytes() == other.read_bytes():
        other.unlink()
        return None
    a, b = pixels(frame), pixels(other)
    if a.shape != b.shape:
        return f"{frame.name} size {a.shape} {b.shape}"
    d = np.abs(a - b).max(axis=2)
    ys, xs = np.nonzero(d)
    return f"{frame.name} {len(xs)} px max {int(d.max())} box x {xs.min()}..{xs.max()} y {ys.min()}..{ys.max()}" if len(xs) else None


frames = sorted((a_dir / "frames").glob("*.ppm"))
with ThreadPoolExecutor(4) as pool:
    results = [r for r in pool.map(compare, frames) if r]
extra = {f.name for f in (b_dir / "frames").glob("*.ppm")} - {f.name for f in frames}
print(f"frames: {len(frames)} compared, {len(results)} differ" + (f", {len(extra)} only in B" if extra else ""))
for line in results[:12]:
    print("  " + line)
if not frames or results or extra:
    wrong.append("frames")


def rows(folder):
    with open(folder / "skip.csv", newline="") as f:
        return {int(r["vblank"]): (r["clock"], r["digest"]) for r in csv.DictReader(f)}


a, b = rows(a_dir), rows(b_dir)
clock = [v for v in sorted(set(a) & set(b)) if a[v][0] != b[v][0]]
digest = [v for v in sorted(set(a) & set(b)) if a[v][1] != b[v][1]]
racing = sum(1 for v in a if a[v][0] != "0")
print(f"VBlanks {len(a)} and {len(b)}, racing {racing}; clock differs {len(clock)} {clock[:3]}, digest differs {len(digest)} {digest[:3]}")
if len(a) != len(b) or not a or clock or digest:
    wrong.append("clock or digest")
states = [folder / "state.bin" for folder in (a_dir, b_dir)]
if all(s.exists() for s in states):
    same = states[0].read_bytes() == states[1].read_bytes()
    print("state dump:", "identical" if same else "DIFFERS")
    if not same:
        wrong.append("state")
else:
    print("state dump: MISSING")
    wrong.append("state")


def cycles(folder):
    found = re.findall(r"stopped after .*", (folder / "log.txt").read_text(encoding="utf-8", errors="replace"))
    return re.sub(r"[\d.]+ ?(s|seconds|ms)\b", "", found[-1]) if found else None


lines = [cycles(a_dir), cycles(b_dir)]
print("end:", lines[0])
if lines[0] is None or lines[0] != lines[1]:
    print("end differs:", lines[1])
    wrong.append("cycles")
print("WRONG: " + ", ".join(wrong) if wrong else "all identical")
sys.exit(1 if wrong else 0)
