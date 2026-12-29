#!/bin/bash
# хост-тест STARSHOT:  bash tests/build_host_starshot.sh [каталог_с_SPR] [секунд]   (по умолчанию samples/star, 16 с); кадры ss_N.ppm падают в текущий каталог данных
set -e
V=$(cd "$(dirname "$0")/.." && pwd); T=$V/tests; O=${TMPDIR:-/tmp}/ss_host; mkdir -p "$O"
gcc -O1 -c -I$V/kernel/include $V/kernel/src/gfx.c -o $O/gfx_k.o
gcc -O1 -c -I$V/apps $EXTRA -DBUF_SPR=ss_spr_buf $V/apps/starshot.c -include $T/ss_decl.h -o $O/ss.o
gcc -O1 -c $T/ss_bufs.c -o $O/ss_bufs.o
g++ -O1 -std=c++17 -w -I$V/apps $T/host_starshot.cpp $O/gfx_k.o $O/ss.o $O/ss_bufs.o -o $O/host_starshot
cd "${1:-$V/samples/star}" && $O/host_starshot . "${2:-16}"
