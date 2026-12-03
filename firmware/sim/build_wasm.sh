#!/bin/sh
# Builds web/sim/shdev-sim.js: the firmware sources + the simulated board and SH7058, as one self-contained
# JavaScript file (the WebAssembly is embedded, so the page still works from file://). Needs Emscripten.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
fw="$here/.."
ver="$(sed -n 's/.*SHDEV_FW_VERSION="\([^"]*\)".*/\1/p' "$fw/CMakeLists.txt")"
mkdir -p "$fw/web/sim"
emcc -O2 -Wall -Wextra -Wno-unused-parameter \
    -Dmain=fw_main -DSHDEV_FW_VERSION="\"$ver-sim\"" -I"$here/include" -I"$here" -I"$fw/src" \
    "$fw/src/main.c" "$fw/src/board.c" "$fw/src/prom.c" "$fw/src/aud.c" "$fw/src/clk.c" \
    "$fw/src/proto.c" "$fw/src/modesense.c" "$fw/src/crc32.c" "$here/sim.c" "$here/sim_wasm.c" \
    -sASYNCIFY -sASYNCIFY_STACK_SIZE=65536 -sMODULARIZE -sEXPORT_NAME=ShdevSim -sSINGLE_FILE \
    -sENVIRONMENT=web,node -sINITIAL_MEMORY=33554432 -sSTACK_SIZE=1048576 \
    -sEXPORTED_RUNTIME_METHODS=ccall,cwrap,UTF8ToString,HEAPU8 \
    -o "$fw/web/sim/shdev-sim.js"
ls -l "$fw/web/sim/shdev-sim.js"
