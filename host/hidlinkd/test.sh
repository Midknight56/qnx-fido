#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -euo pipefail
cd "$(dirname "$0")/../.."
work=$(mktemp -d)
trap 'rm -f "$work/hidlinkd"; rmdir "$work"' EXIT
gcc -std=c11 -Wall -Wextra -Werror -pedantic -Iinclude host/hidlinkd/main.c -o "$work/hidlinkd"
LC_ALL=C PYTHONDONTWRITEBYTECODE=1 python3 host/hidlinkd/test_bridge.py "$work/hidlinkd"
