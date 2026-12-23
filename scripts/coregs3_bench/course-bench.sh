#!/bin/bash
# TASK-090 course cutover, steps 3 and 4: the speed of the track and of the cars on the graphics card. Run it as kind `bench` of
# the agent queue.
#
#   course-bench.sh <night|licence|showroom> <exe> [ENV=VAL ...]
#
# Runs without a window at 3x. SIDES names the sides (default "off track both"): off, track (GT4_COREGS3_COURSE=1), cars
# (GT4_COREGS3_CARS=1), both, or light0 (both, with the lighting of the cars left to the microcode). They run in that order and
# then backwards, ROUNDS times over (default 1), so a slow drift of the PC weighs on every side alike. Each run gets its own copy
# of a prepared shader cache: a session records the variants it met, and the next one with the same folder would then draw with
# the general pipeline. Prints the mean of each side, the spread of its equal runs and the change (course_bench_table.py).
# Any other name in SIDES takes its switches from SIDE_<NAME>, as SIDE_DEPTH="GT4_COREGS3_COURSE=1 GT4_CORE2_ROP=1" (step 5).
# CACHE_<NAME>=<tag> gives a side a prepared cache of its own, course-cache-clean-x<scale>-<CARD>-<tag>: other ways of drawing ask for
# other variants.
# GT4_HW_ADAPTER=<name of the card> picks the card; each card has a prepared shader cache of its own. CARD=<word> names the runs.
# env: FRAMES LO HI (the measured VBlanks) SCALE=3
#      CEILING=1 measures the ceiling of the track instead: the sides are off and the race without the track's GS work (the VU1
#      programs still run).
here=$(cd "$(dirname "$0")" && pwd)
bench=$(cd "$here/../coregs2_bench" && pwd)
scene=$1; exe=$2; shift 2
source "$bench/common.sh"
scale=${SCALE:-3}
clean=$GT4_BENCH_OUT/course-cache-clean-x$scale${CARD:+-$CARD}${CACHE_TAG:+-$CACHE_TAG}
if [ ! -e "$clean/variants.bin" ]; then
  mkdir -p "$clean"
  GT4_HW_SHADER_CACHE="$(cygpath -w "$clean")" "$exe" --prepare-shaders --prepare-scale "$scale" 2>&1 | tail -1
fi
[ -n "$PREPARE_ONLY" ] && exit 0
case $scene in
  night) frames=${FRAMES:-9000}; lo=${LO:-7800}; hi=${HI:-9000} ;;
  licence) frames=${FRAMES:-}; lo=${LO:-1200}; hi=${HI:-100000} ;;
  showroom) frames=${FRAMES:-7800}; lo=${LO:-7400}; hi=${HI:-7800} ;;
  *) echo "unknown scene $scene"; exit 2 ;;
esac
order=(${SIDES:-off track both}); [ -n "$CEILING" ] && order=(off ceiling)
back=(); for side in "${order[@]}"; do back=("$side" "${back[@]}"); done
turns=(); for round in $(seq 1 "${ROUNDS:-1}"); do for side in "${order[@]}" "${back[@]}"; do turns+=("$side"); done; done
runs=(); labels=(); n=0
# The clock of an NVIDIA card falls with little load, and its times grow: one line of clock and load every half second, for each run's mean.
clocks=$GT4_BENCH_OUT/course-bench-clocks.csv
clock_of() { awk -F', ' -v a="$1" -v b="$2" '{split($1, t, " "); if (t[2] >= a && t[2] <= b) {c += $2; u += $3; k++}} END {if (k) printf "clock %d MHz, load %d%%", c / k, u / k}' "$clocks"; }
if [ "$CARD" = rtx ] && command -v nvidia-smi > /dev/null; then
  nvidia-smi --query-gpu=timestamp,clocks.gr,utilization.gpu --format=csv,noheader,nounits -lms 500 > "$clocks" &
  sampler=$!
  trap 'kill $sampler 2> /dev/null' EXIT
fi
for name in "${turns[@]}"; do
  n=$((n + 1)); turn=${CARD:+$CARD-x$scale-}$name-$n; labels+=("$name")
  cache=$GT4_BENCH_OUT/course-cache-run
  own=CACHE_${name^^}; prepared=$clean; [ -n "${!own}" ] && prepared=$GT4_BENCH_OUT/course-cache-clean-x$scale${CARD:+-$CARD}-${!own}
  [ -e "$prepared/prepared.bin" ] || { echo "no prepared cache at $prepared"; exit 1; }
  rm -rf "$cache"; cp -r "$prepared" "$cache"
  case $name in
    off) side=(GT4_COREGS3_COURSE=0 GT4_COREGS3_CARS=0) ;;
    track) side=(GT4_COREGS3_COURSE=1 GT4_COREGS3_CARS=0) ;;
    cars) side=(GT4_COREGS3_COURSE=0 GT4_COREGS3_CARS=1) ;;
    both) side=(GT4_COREGS3_COURSE=1 GT4_COREGS3_CARS=1) ;;
    light0) side=(GT4_COREGS3_COURSE=1 GT4_COREGS3_CARS=1 GT4_COREGS3_CAR_LIGHT=0) ;;
    ceiling) side=(GT4_COREGS3=shadow GT4_COREGS3_DROP_PASSES=5) ;;
    *) own=SIDE_${name^^}; [ -n "${!own}" ] || { echo "unknown side $name"; exit 2; }; side=(${!own}) ;;
  esac
  every=${REPORT_EVERY:-200}  # the reports the averages are made of
  switches=(GT4_MTVU_REPORT_EVERY=$every GT4_HW_PROFILE_EVERY=$every GT4_HW_GPU_TIMING=1 "GT4_HW_SHADER_CACHE=$(cygpath -w "$cache")" "${side[@]}" "$@")
  export SCALE=$scale EVERY=100000 FROM=999999
  began=$(date +%H:%M:%S)
  case $scene in
    night) FRAMES=$frames bash "$bench/night-run.sh" "cb-$turn" "$exe" "${switches[@]}" > /dev/null; run=night-cb-$turn ;;
    licence) LAST=$frames bash "$bench/replay-run.sh" licenca-b1 "cb-$turn" "$exe" "${switches[@]}" > /dev/null; run=replay-licenca-b1-cb-$turn ;;
    showroom) FRAMES=$frames bash "$bench/arcade-run.sh" "cb-$turn" "$exe" "${switches[@]}" > /dev/null; run=arcade-cb-$turn ;;
  esac
  runs+=("$run")
  proof="\[course\] compute stage"; [ "$name" = ceiling ] && proof="GT4_COREGS3_DROP_PASSES=5"
  if [[ " ${side[*]} " == *COREGS3_C*=1* || $name = ceiling ]] && ! grep -qa "$proof" "$GT4_BENCH_OUT/$run/log.txt"; then echo "$turn: the switch had no effect"; exit 1; fi
  echo "$turn: $(grep -h 'stopped after' "$GT4_BENCH_OUT/$run/log.txt" | tail -1) $(grep -ohE 'deferred=[0-9]+' "$GT4_BENCH_OUT/$run/log.txt" | tail -1) $([ -n "$sampler" ] && clock_of "$began" "$(date +%H:%M:%S)")"
done
SUMMARY_LO=$lo SUMMARY_HI=$hi python "$(cygpath -w "$bench/cpu_summary.py")" "${runs[@]}" | tee "$GT4_BENCH_OUT/course-bench-$scene${CARD:+-$CARD-x$scale}${CEILING:+-ceiling}${TAG:+-$TAG}.txt" | python "$(cygpath -w "$here/course_bench_table.py")" "${labels[@]}"
