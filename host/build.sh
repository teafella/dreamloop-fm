#!/bin/sh
# host simulator build; strict warnings, 32-bit to look like the FM-1 where it matters
set -e
cd "$(dirname "$0")"
SRC="../app/pl_engine.c ../app/pl_hort.c ../app/pl_lxr.c ../app/pl_gfx.c ../app/pl_data.c ../app/pl_rand.c ../app/pl_seq.c ../app/pl_lab.c ../app/pl_undo.c ../app/pl_pages.c ../app/pl_store.c ../app/pl_ui.c ../app/pl_draw.c ../app/pl_splash.c ../app/pl_grid.c ../app/pl_sync.c ../app/pl_main.c"
${CXX:-clang++} ${CFLAGS:--O2 -g} -std=gnu++11 -fno-exceptions -fno-rtti -fno-threadsafe-statics -I../app/plaits -w -c ../app/pl_plaits.cpp -o pl_plaits.o
${CC:-clang} ${CFLAGS:--O2 -g} -std=gnu99 -Wall -Wextra -Wno-unused-parameter -Wno-unused-function -Wshadow -Wdouble-promotion -fno-builtin -DPL_SIM -o sim sim.c $SRC pl_plaits.o
