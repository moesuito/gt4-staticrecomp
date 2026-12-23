"""The rows of cpu_summary.py that matter for the course cutover: per side the mean of its runs, half the distance between its lowest
and highest run, and the change against the first side.

usage: cpu_summary.py <run> ... | course_bench_table.py <side of each run> ...
"""
import re
import sys

sides = sys.argv[1:]
order = list(dict.fromkeys(sides))
wanted = ("process_cpu", "gs_cpu", "mtvu_vu1_program", "mtvu_worker_busy", "ee_thread_cpu", "gpu_busy", "gpu_draw_passes", "wall", "x_total", "x_readback")
print(f"{'ms per VBlank':20s}" + "".join(f"{side:>17s}" + ("" if side == order[0] else f"{'change':>8s}") for side in order))
for line in sys.stdin:
    fields = line.split()
    if not fields or not fields[0].startswith(wanted):
        continue
    values = [float(v) for v in fields[1:] if re.fullmatch(r"-?[\d.]+", v)]
    if len(values) != len(sides):
        continue
    text, first = f"{fields[0]:20s}", None
    for side in order:
        own = [v for v, s in zip(values, sides) if s == side]
        mean = sum(own) / len(own)
        text += f"{mean:9.3f} +-{(max(own) - min(own)) / 2:5.3f}"
        if first is None:
            first = mean
        else:
            text += f"{100 * (mean - first) / first:+7.1f}%" if first else f"{'-':>8s}"
    print(text)
