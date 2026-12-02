#!/bin/sh
# Host-side unit tests (no hardware needed).
set -e
cd "$(dirname "$0")"
cc -O1 -Wall -I../src -DSHDEV_FW_VERSION='"test"' test_host.c ../src/modesense.c ../src/proto.c ../src/crc32.c -lm -o test_host
./test_host
cd .. && python3 -m unittest -v host/test_shdev.py 2>&1 | tail -3
