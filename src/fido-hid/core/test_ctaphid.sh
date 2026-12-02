#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first

set -eu
export LC_ALL=C
core="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
work="$(mktemp -d)"
trap 'rm -f "$work/test_ctaphid.o" "$work/t1"; rmdir "$work"' EXIT
flags=(-std=c11 -Wall -Wextra -Werror -pedantic)

cc "${flags[@]}" -c "$core/test_ctaphid.c" -o "$work/test_ctaphid.o"
cc "${flags[@]}" "$work/test_ctaphid.o" "$core/ctaphid.c" -o "$work/t1"
timeout 30s python3 -B "$core/test_softkey_bridge.py" "$work/t1"
