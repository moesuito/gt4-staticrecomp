"""Where the graphics card's time goes: the isolated cost of every command of some VBlanks, by cause.

usage: gpu_profile_table.py <log of a run> [...]

The runs need GT4_CORE2_GPU_PROFILE_AT=<vblank>[,<vblank>...] and GT4_CORE2_GPU_PROFILE_ORDER=1. During those VBlanks each command
waits for the one before and is timed alone, so the numbers are the cost of each command by itself: what runs at the same time in a
normal frame is counted twice here, and the waits between commands are not counted at all. Prints the mean per VBlank and the share
of each class, one column per log. A draw belongs to the first class of CLASSES whose rule holds.
"""
import re
import sys
from collections import defaultdict


def classify(label):
    """The class of one command, from the label Gpu::Draw or Gpu::touch gave it."""
    if not label.startswith("draw "):
        return "other: " + label.split(" rect")[0]
    f = dict(re.findall(r"(\w+)=(\S+)", label))
    fbmsk = int(re.findall(r"fbmsk=([0-9a-f]{8})", label)[0], 16)
    lanes = {"0": 0xFFFFFFFF, "1": 0x00FFFFFF, "2": 0x80F8F8F8}[f["fmt"]]
    course = " items" if f["course"] != "0" else ""
    area = float(f["area"].rstrip("M"))
    width, height = map(int, re.match(r"draw (\d+)x(\d+)", label).groups())
    whole = area * 1e6 >= 0.4 * width * height and f["course"] == "0" and int(f["prims"]) <= 64
    keeps = fbmsk & lanes
    blend = f["blend"] != "off" and keeps != lanes
    name = []
    if f["date"] != "0":
        name.append("destination alpha test")
    if blend:
        name.append("blend " + f["blend"])
    if keeps and keeps != lanes and any((keeps >> s & 255) not in (0, (lanes >> s) & 255) for s in (0, 8, 16, 24)):
        name.append("FBMSK within a byte")
    if not name:
        name.append("depth only" if keeps == lanes else "opaque")
    if f["ate"] != "0" and f["atst"] != "1":
        name.append("alpha test" if f["afail"] == "0" else "alpha test, AFAIL " + f["afail"])
    test = "test" in label.split(" z=")[1].split(" ate")[0]
    write = "+write" in label.split(" z=")[1].split(" ate")[0]
    name.append({(0, 0): "no Z", (0, 1): "Z write", (1, 0): "Z test", (1, 1): "Z test+write"}[(int(test), int(write))])
    kind = "full screen" if whole and width >= 512 else "effect" if whole or width < 512 else "scene"
    way = " [attachments]" if f["rop"] == "1" else ""
    return f"{kind}: {', '.join(name)}{way}"


columns = []
for path in sys.argv[1:]:
    text = open(path, encoding="utf-8", errors="replace").read()
    vblanks = len(re.findall(r"\[core2\] gpu profile: \d+ commands", text))
    total = defaultdict(float)
    count = defaultdict(int)
    for ms, label in re.findall(r"\[core2\] gpu order +\d+ +([\d.]+) ms (.*)", text):
        cause = classify(label)
        total[cause] += float(ms) / max(vblanks, 1)
        count[cause] += 1
    columns.append((path, vblanks, total, count))
rows = sorted({k for c in columns for k in c[2]}, key=lambda k: -max(c[2].get(k, 0) for c in columns))
for path, vblanks, total, _ in columns:
    print(f"{path}: {vblanks} VBlanks, {sum(total.values()):.3f} ms per VBlank of isolated time")
print(f"{'':72s}" + "".join(f"{'ms':>8s}{'share':>7s}{'count':>7s}" for _ in columns))
for row in rows:
    line = f"{row:72s}"
    for _, vblanks, total, count in columns:
        whole = sum(total.values()) or 1
        line += f"{total.get(row, 0):8.3f}{100 * total.get(row, 0) / whole:6.1f}%{count.get(row, 0) / max(vblanks, 1):7.1f}"
    print(line)
