#!/usr/bin/env bash
# The CPU references of the item programs (lighting_oracle.cpp) and of the output loops (oracle.cpp) against the recompiled microcode
# on random items. A few seconds.
# usage: run.sh [items per stub, default 5000] [items per lighting entry, default 2000]   GT4_ASSETS_ROOT = the checkout that has private/ (read only)
set -e
cd "$(dirname "$0")/../../.."
ASSETS="${GT4_ASSETS_ROOT:-/c/Antigravity/gt4-staticrecomp}"
VU1="${GT4_VU1_GENERATED_DIR:-$ASSETS/private/slice397-vu1-gen}"
CXX="${CXX:-/c/Program Files/LLVM/bin/clang++.exe}"
OUT=build/course-oracle
mkdir -p "$OUT"
"$ASSETS/private/tooling-venv/Scripts/python.exe" scripts/coregs3_bench/course_oracle/extract.py "$VU1" "$OUT/programs.cpp"
FLAGS=(-std=c++20 -O2 -Itools/vu_recomp/src -Inative/coregs3 "-I$ASSETS/private/references/ps2-web-recomp/runtime/include")
"$CXX" "${FLAGS[@]}" -w -c "$OUT/programs.cpp" -o "$OUT/programs.o" &
PROGRAMS=$!
"$CXX" "${FLAGS[@]}" -c scripts/coregs3_bench/course_oracle/oracle.cpp -o "$OUT/oracle.o"
"$CXX" "${FLAGS[@]}" -c native/coregs3/coregs3_course_program.cpp -o "$OUT/reference.o"
"$CXX" "${FLAGS[@]}" -c scripts/coregs3_bench/course_oracle/lighting_oracle.cpp -o "$OUT/lighting_oracle.o"
"$CXX" "${FLAGS[@]}" -c native/coregs3/coregs3_vu1_lighting.cpp -o "$OUT/lighting.o"
wait $PROGRAMS
"$CXX" "$OUT/programs.o" "$OUT/oracle.o" "$OUT/reference.o" -o "$OUT/oracle.exe"
"$CXX" "$OUT/programs.o" "$OUT/lighting_oracle.o" "$OUT/lighting.o" -o "$OUT/lighting_oracle.exe"
"$OUT/oracle.exe" "${1:-5000}" &
ORACLE=$!
"$OUT/lighting_oracle.exe" roots &
ROOTS=$!
"$OUT/lighting_oracle.exe" "${2:-2000}" > "$OUT/lighting.txt" || { cat "$OUT/lighting.txt"; wait $ORACLE; exit 1; }
wait $ORACLE
wait $ROOTS
cat "$OUT/lighting.txt"
