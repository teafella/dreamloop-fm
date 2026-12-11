#!/bin/sh
# The sound sweeps: the app's engine driven directly. Builds build/sweep/render (build/ is not in git); see README.md.
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
OUT="$ROOT/build/sweep"
mkdir -p "$OUT"
clang++ -O2 -std=gnu++11 -fno-exceptions -fno-rtti -fno-threadsafe-statics -I"$ROOT/app/plaits" -w -c "$ROOT/app/pl_plaits.cpp" -o "$OUT/pl_plaits.o"
sed 's/^int main(int argc, char \*\*argv)/int sim_main(int argc, char **argv)/' "$ROOT/host/sim.c" > "$OUT/sim_lib.c"
printf '\nvoid harness_init(void) { memset(flash, 0xFF, sizeof flash); ms = 1000; pl_app_init(SR, ms); }\n' >> "$OUT/sim_lib.c"
SRC=""
for f in engine hort lxr gfx data rand seq lab undo store ui draw splash grid main; do SRC="$SRC $ROOT/app/pl_$f.c"; done
clang -O2 -std=gnu99 -w -fno-builtin -DPL_SIM -DNEWAPI -I"$ROOT/app" -I"$ROOT/host" -o "$OUT/render" "$OUT/sim_lib.c" "$HERE/render.c" $SRC "$OUT/pl_plaits.o"
