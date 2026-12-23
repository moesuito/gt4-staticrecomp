#!/bin/bash
# TASK-090 course cutover, step 3: the track drawn by the graphics card against the normal run, on one scene.
#
#   course-identity.sh <scene> <exe> [ENV=VAL ... for the second run]
#
# scene: night (Hong Kong Reverse), arcade (menus, showroom, race start), licence (the licence replay); with a Spec II exe also
# spec2-night (C.S. Route 5), spec2-george (George V Paris, from the menus) and george-lap (the recorded lap of George V). Both runs go at the same time, without a window: `off` with the switch off, `on` with
# GT4_COREGS3_COURSE=1. Then every dumped frame, the race clock, the simulation digest, the state dump and the cycle count are
# compared. Exit code 1 on any difference.
#
# env: NAME=<run prefix, default the scale> SCALE=3 EVERY=100 FROM/FRAMES/DUMP_AT=<of the scene>
#      REUSE_OFF=1 keeps the `off` run of the same NAME (for a second look at the other side with another switch)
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
if [ -z "$REUSE_OFF" ]; then run off & fi
run on GT4_COREGS3_COURSE=1 "$@" &
wait
for side in off on; do echo "$side: $(tail -1 "$(folder $side)/exit.txt")"; done
wrong=0
python "$(cygpath -w "$here/course_identity.py")" "$(cygpath -w "$(folder off)")" "$(cygpath -w "$(folder on)")" || wrong=1
grep -h "^\[course\]" "$(folder on)/log.txt" | tail -24
[ $wrong = 0 ] && echo "COURSE-IDENTITY-OK $scene ${scale}x" || echo "COURSE-IDENTITY-WRONG $scene ${scale}x"
exit $wrong
