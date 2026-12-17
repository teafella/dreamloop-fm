#!/bin/sh
# the browser build: clang's wasm32 target, no C library, no emscripten
set -e
cd "$(dirname "$0")"
SRC="../app/pl_engine.c ../app/pl_hort.c ../app/pl_lxr.c ../app/pl_gfx.c ../app/pl_data.c ../app/pl_rand.c ../app/pl_seq.c ../app/pl_lab.c ../app/pl_undo.c ../app/pl_pages.c ../app/pl_store.c ../app/pl_ui.c ../app/pl_draw.c ../app/pl_splash.c ../app/pl_grid.c ../app/pl_sync.c ../app/pl_main.c"
clang --target=wasm32-unknown-unknown -x c++ -std=gnu++11 -O2 -ffp-contract=off -fno-builtin -nostdlib -ffreestanding \
  -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-c++-static-destructors -fvisibility=hidden -w -I../app -I../app/plaits/shim -I../app/plaits \
  -c ../app/pl_plaits.cpp -o pl_plaits.wasm.o
clang --target=wasm32-unknown-unknown -std=gnu99 -O2 -ffp-contract=off -fno-builtin -nostdlib -ffreestanding \
  -Wall -Wno-unused-function -I../app -fvisibility=hidden -DLXR_NO_PRIVATE -DHORT_NO_PRIVATE \
  -Wl,--no-entry -Wl,--export-dynamic -Wl,--strip-all -Wl,-z,stack-size=262144 -Wl,--initial-memory=4194304 \
  -o playloop.wasm.tmp emu.c $SRC pl_plaits.wasm.o
mv playloop.wasm.tmp playloop.wasm   # (a failed link keeps the old playloop.wasm)
cp playloop.wasm ../docs/playloop.wasm   # (the viewer page renders WAVs with it)
ls -la playloop.wasm
