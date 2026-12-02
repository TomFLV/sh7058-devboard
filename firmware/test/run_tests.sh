#!/bin/sh
# Host-side unit tests (no hardware needed). Builds into a temp dir, never into the source tree.
set -e
here="$(cd "$(dirname "$0")" && pwd)"
tmp="$(mktemp -d)"
trap 'rm -rf "$tmp"' EXIT
cc -O1 -Wall -I"$here/../src" -DSHDEV_FW_VERSION='"test"' "$here/test_host.c" \
   "$here/../src/modesense.c" "$here/../src/proto.c" "$here/../src/crc32.c" -lm -o "$tmp/test_host"
"$tmp/test_host"
cd "$here/.." && PYTHONDONTWRITEBYTECODE=1 python3 -m unittest -v host/test_shdev.py 2>&1 | tail -3
