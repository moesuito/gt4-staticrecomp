#!/bin/bash
# TASK-090 course cutover, step 3: the speed of the track on the graphics card. Run it as kind `bench` of the agent queue.
#
#   course-bench.sh <night|licence> <exe> [ENV=VAL ...]
#
# Four runs without a window at 3x, in the order off, on, on, off, so a slow drift of the PC weighs on both sides alike. Each run
# gets its own copy of a prepared shader cache: a session records the variants it met, and the next one with the same folder would
# then draw with the general pipeline. Prints the averages of the race (cpu_summary.py) and the two means.
# env: FRAMES LO HI (the measured VBlanks) SCALE=3
#      CEILING=1 measures the ceiling instead: `on` is then the race without the track's GS work (the VU1 programs still run).
here=$(cd "$(dirname "$0")" && pwd)
bench=$(cd "$here/../coregs2_bench" && pwd)
scene=$1; exe=$2; shift 2
source "$bench/common.sh"
scale=${SCALE:-3}
clean=$GT4_BENCH_OUT/course-cache-clean-x$scale
if [ ! -e "$clean/variants.bin" ]; then
  mkdir -p "$clean"
  GT4_HW_SHADER_CACHE="$(cygpath -w "$clean")" "$exe" --prepare-shaders --prepare-scale "$scale" 2>&1 | tail -1
fi
[ -n "$PREPARE_ONLY" ] && exit 0
case $scene in
  night) frames=${FRAMES:-9000}; lo=${LO:-7800}; hi=${HI:-9000} ;;
  licence) frames=${FRAMES:-}; lo=${LO:-1200}; hi=${HI:-100000} ;;
  *) echo "unknown scene $scene"; exit 2 ;;
esac
runs=()
for turn in off1 on1 on2 off2; do
  cache=$GT4_BENCH_OUT/course-cache-run
  rm -rf "$cache"; cp -r "$clean" "$cache"
  side=(GT4_COREGS3_COURSE=0); [ "${turn:0:2}" = on ] && side=(GT4_COREGS3_COURSE=1)
  [ "${turn:0:2}" = on ] && [ -n "$CEILING" ] && side=(GT4_COREGS3=shadow GT4_COREGS3_DROP_PASSES=5)
  switches=(GT4_MTVU_REPORT_EVERY=600 GT4_HW_PROFILE_EVERY=600 GT4_HW_GPU_TIMING=1 "GT4_HW_SHADER_CACHE=$(cygpath -w "$cache")" "${side[@]}" "$@")
  export SCALE=$scale EVERY=100000 FROM=999999
  if [ "$scene" = night ]; then
    FRAMES=$frames bash "$bench/night-run.sh" "cb-$turn" "$exe" "${switches[@]}" > /dev/null; run=night-cb-$turn
  else
    LAST=$frames bash "$bench/replay-run.sh" licenca-b1 "cb-$turn" "$exe" "${switches[@]}" > /dev/null; run=replay-licenca-b1-cb-$turn
  fi
  runs+=("$run")
  proof="\[course\] compute stage"; [ -n "$CEILING" ] && proof="GT4_COREGS3_DROP_PASSES=5"
  if [ "${turn:0:2}" = on ] && ! grep -qa "$proof" "$GT4_BENCH_OUT/$run/log.txt"; then echo "$turn: the switch had no effect"; exit 1; fi
  echo "$turn: $(grep -h 'stopped after' "$GT4_BENCH_OUT/$run/log.txt" | tail -1) $(grep -ohE 'deferred=[0-9]+' "$GT4_BENCH_OUT/$run/log.txt" | tail -1)"
done
SUMMARY_LO=$lo SUMMARY_HI=$hi python "$(cygpath -w "$bench/cpu_summary.py")" "${runs[@]}" | tee "$GT4_BENCH_OUT/course-bench-$scene${CEILING:+-ceiling}.txt" | python "$(cygpath -w "$here/course_bench_table.py")"
