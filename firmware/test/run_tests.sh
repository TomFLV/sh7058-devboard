#!/bin/sh
# Host-side tests (no hardware needed). Builds into a temp dir, never into the source tree.
# Exits non-zero if anything fails to build or any test fails.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
src="$here/../src"
sim="$here/../sim"
tmp="$(mktemp -d)"
trap 'rc=$?; rm -rf "$tmp"; exit $rc' EXIT
CC="${CC:-cc}"
CFLAGS="-O1 -Wall -Wextra -Wno-unused-parameter -Werror"

# protocol parser, arm state, MODE_SENSE decoder, CRC32
$CC $CFLAGS -I"$src" -DSHDEV_FW_VERSION='"test"' "$here/test_host.c" \
    "$src/modesense.c" "$src/proto.c" "$src/crc32.c" -lm -o "$tmp/test_host"
"$tmp/test_host"

# reset / mode-latch interlocks of src/board.c against a simulated board
$CC $CFLAGS -I"$here/stubs" -I"$src" -DSHDEV_FW_VERSION='"test"' "$here/test_board.c" \
    "$src/board.c" "$src/modesense.c" "$src/proto.c" -lm -o "$tmp/test_board"
"$tmp/test_board"

# end to end: the unmodified firmware against the simulated board and SH7058 (firmware/sim).
# The firmware's main() is renamed so the test can run it as a coroutine; that needs ucontext (Linux/glibc).
if [ "$(uname -s)" = Linux ]; then
    mkdir "$tmp/sim"
    for f in main board prom aud clk proto modesense crc32; do
        $CC $CFLAGS -Dmain=fw_main -DSHDEV_FW_VERSION='"sim"' -I"$sim/include" -I"$sim" -I"$src" \
            -c "$src/$f.c" -o "$tmp/sim/$f.o"
    done
    $CC $CFLAGS -I"$sim/include" -I"$sim" -I"$src" -c "$sim/sim.c" -o "$tmp/sim/sim.o"
    $CC $CFLAGS -I"$sim" -I"$src" -c "$here/test_sim.c" -o "$tmp/sim/test_sim.o"
    $CC "$tmp"/sim/*.o -lm -o "$tmp/test_sim"
    "$tmp/test_sim"
else
    echo "NOTE: not Linux, simulator end-to-end test skipped"
fi

# host CLI
cd "$here/.."
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest host/test_shdev.py

# web UI logic (needs Node.js; skipped with a notice when it is not installed)
if command -v node >/dev/null 2>&1; then
    node "$here/test_web.js"
else
    echo "NOTE: node not found, web UI test skipped"
fi
