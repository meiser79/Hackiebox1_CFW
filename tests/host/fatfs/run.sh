#!/bin/sh
# Host test of the free space of the card (src/fatfs/ff.c).
# SPDX-License-Identifier: GPL-3.0-or-later
set -e
cd "$(dirname "$0")/../../.."
B=build/host; mkdir -p $B
gcc -fsanitize=address,undefined -fno-sanitize-recover=all -g -O1 -w -Isrc -Ithird_party/fatfs -o $B/fatfs_test tests/host/fatfs/harness.c src/fatfs/ff.c
ASAN_OPTIONS=detect_leaks=0 $B/fatfs_test
