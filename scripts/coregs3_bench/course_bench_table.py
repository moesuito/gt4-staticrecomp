"""The rows of cpu_summary.py that matter for the course cutover, with the means of the two off and the two on runs.

usage: cpu_summary.py <off1> <on1> <on2> <off2> | course_bench_table.py
"""
import re
import sys

wanted = ("process_cpu", "gs_cpu", "mtvu_vu1_program", "mtvu_worker_busy", "ee_thread_cpu", "gpu_busy", "gpu_draw_passes", "wall", "x_total", "x_readback")
print(f"{'ms per VBlank':20s}{'off 1':>9s}{'on 1':>9s}{'on 2':>9s}{'off 2':>9s}{'off':>9s}{'on':>9s}{'change':>9s}")
for line in sys.stdin:
    fields = line.split()
    if not fields or not fields[0].startswith(wanted):
        continue
    values = [float(v) for v in fields[1:5] if re.fullmatch(r"-?[\d.]+", v)]
    if len(values) != 4:
        continue
    off, on = (values[0] + values[3]) / 2, (values[1] + values[2]) / 2
    change = f"{100 * (on - off) / off:+.1f}%" if off else "-"
    print(f"{fields[0]:20s}" + "".join(f"{v:9.3f}" for v in values) + f"{off:9.3f}{on:9.3f}{change:>9s}")
