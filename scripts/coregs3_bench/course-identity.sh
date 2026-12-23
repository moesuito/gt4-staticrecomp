#!/bin/bash
# TASK-090 course cutover, steps 3 and 4: the track and the cars drawn by the graphics card against the normal run, on one scene.
#
#   course-identity.sh <scene> <exe> [ENV=VAL ... for the other runs]
#
# scene: night (Hong Kong Reverse), arcade (menus, showroom, race start), licence (the licence replay); with a Spec II exe also
# spec2-night (C.S. Route 5), spec2-george (George V Paris, from the menus) and george-lap (the recorded lap of George V).
# The runs go at the same time, without a window (the game reads the PC's clock, so cycles only compare between runs that start
# together): `off` with the switches off, and the others SIDES names: `both` (track and cars), `cars` (alone), `track` (alone).
# Then every dumped frame, the race clock, the simulation digest, the state dump and the cycle count of each are compared with
# `off`. Exit code 1 on any difference.
#
# env: NAME=<run prefix, default the scale> SCALE=3 EVERY=100 FROM/FRAMES/DUMP_AT=<of the scene>
#      SIDES="both cars" (default); any other name takes its switches from SIDE_<NAME> (step 5)  REUSE_OFF=1 keeps the `off` run of the same NAME
here=$(cd "$(dirname "$0")" && pwd)
bench=$(cd "$here/../coregs2_bench" && pwd)
scene=$1; exe=$2; shift 2
source "$bench/common.sh"
scale=${SCALE:-3}
name=course-${NAME:-x$scale}
case $scene in
  night) from=${FROM:-4000}; frames=${FRAMES:-8600}; dump=${DUMP_AT:-7400}; folder() { echo "$GT4_BENCH_OUT/night-$name-$1"; } ;;
  arcade) from=${FROM:-700}; frames=${FRAMES:-9800}; dump=${DUMP_AT:-9300}; folder() { echo "$GT4_BENCH_OUT/arcade-$name-$1"; } ;;
  licence) from=${FROM:-100}; frames=${FRAMES:-}; dump=${DUMP_AT:-2500}; folder() { echo "$GT4_BENCH_OUT/replay-licenca-b1-$name-$1"; } ;;
  spec2-night) from=${FROM:-10000}; frames=${FRAMES:-22000}; dump=${DUMP_AT:-21000}; folder() { echo "$GT4_BENCH_OUT/$scene-$name-$1"; } ;;
  spec2-george) from=${FROM:-10000}; frames=${FRAMES:-27000}; dump=${DUMP_AT:-22000}; folder() { echo "$GT4_BENCH_OUT/$scene-$name-$1"; } ;;
  george-lap) from=${FROM:-1000}; frames=${FRAMES:-}; dump=${DUMP_AT:-7000}; folder() { echo "$GT4_BENCH_OUT/replay-george-volta2-$name-$1"; } ;;
  *) echo "unknown scene $scene"; exit 2 ;;
esac
run() {  # <off|on> [ENV=VAL ...]
  local side=$1; shift
  local out; out=$(folder "$side")
  rm -rf "$out"; mkdir -p "$out"
  local common=(GT4_FRAME_SKIP_FORCE=1 "GT4_FRAME_SKIP_LOG=$(cygpath -w "$out/skip.csv")" GT4_FRAME_SKIP_DUMP_AT=$dump
                "GT4_FRAME_SKIP_DUMP_FILE=$(cygpath -w "$out/state.bin")")
  export SCALE=$scale EVERY=${EVERY:-100} FROM=$from
  case $scene in
    night) FRAMES=$frames bash "$bench/night-run.sh" "$name-$side" "$exe" "${common[@]}" "$@" ;;
    arcade) FRAMES=$frames bash "$bench/arcade-run.sh" "$name-$side" "$exe" "${common[@]}" "$@" ;;
    licence) LAST=$frames bash "$bench/replay-run.sh" licenca-b1 "$name-$side" "$exe" "${common[@]}" "$@" ;;
    spec2-*) FRAMES=$frames bash "$bench/spec2-run.sh" "${scene#spec2-}" "$name-$side" "$exe" "${common[@]}" "$@" ;;
    george-lap) LAST=$frames bash "$bench/replay-run.sh" george-volta2 "$name-$side" "$exe" "${common[@]}" "$@" ;;
  esac > "$out/exit.txt"
}
sides=(${SIDES:-both cars})
if [ -z "$REUSE_OFF" ]; then run off GT4_COREGS3_COURSE=0 GT4_COREGS3_CARS=0 & fi
for side in "${sides[@]}"; do
  case $side in
    both) switches=(GT4_COREGS3_COURSE=1 GT4_COREGS3_CARS=1) ;;
    cars) switches=(GT4_COREGS3_COURSE=0 GT4_COREGS3_CARS=1) ;;
    track) switches=(GT4_COREGS3_COURSE=1 GT4_COREGS3_CARS=0) ;;
    *) own=SIDE_${side^^}; [ -n "${!own}" ] || { echo "unknown side $side"; exit 2; }; switches=(${!own}) ;;
  esac
  run "$side" "${switches[@]}" "$@" &
done
wait
echo "off: $(tail -1 "$(folder off)/exit.txt")"
wrong=0
for side in "${sides[@]}"; do
  echo "-- $side: $(tail -1 "$(folder "$side")/exit.txt")"
  same=OK
  python "$(cygpath -w "$here/course_identity.py")" "$(cygpath -w "$(folder off)")" "$(cygpath -w "$(folder "$side")")" || same=WRONG
  [ $same = OK ] || wrong=1
  grep -h "^\[course\]" "$(folder "$side")/log.txt" | tail -40
  echo "COURSE-IDENTITY-$same $scene ${scale}x $side"
done
exit $wrong
