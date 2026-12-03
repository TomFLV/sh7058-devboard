#!/bin/sh
# Host-side unit tests (no hardware needed). Builds into a temp dir, never into the source tree.
# Exits non-zero if anything fails to build or any test fails.
set -eu
here="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rc=$?; rm -rf "$tmp"; exit $rc' EXIT
CC="${CC:-cc}"
CFLAGS="-O1 -Wall -Wextra -Wno-unused-parameter -Werror"

# protocol parser, arm state, MODE_SENSE decoder, CRC32
$CC $CFLAGS -I"$here/../src" -DSHDEV_FW_VERSION='"test"' "$here/test_host.c" \
   "$here/../src/modesense.c" "$here/../src/proto.c" "$here/../src/crc32.c" -lm -o "$tmp/test_host"
"$tmp/test_host"

# reset / mode-latch interlocks of src/board.c against a simulated board
$CC $CFLAGS -I"$here/stubs" -I"$here/../src" -DSHDEV_FW_VERSION='"test"' "$here/test_board.c" \
   "$here/../src/board.c" "$here/../src/modesense.c" "$here/../src/proto.c" -lm -o "$tmp/test_board"
"$tmp/test_board"

# host CLI
cd "$here/.."
PYTHONDONTWRITEBYTECODE=1 python3 -m unittest host/test_shdev.py

# web UI logic (needs Node.js; skipped with a notice when it is not installed)
if command -v node >/dev/null 2>&1; then
    node "$here/test_web.js"
else
    echo "NOTE: node not found, web UI test skipped"
fi
