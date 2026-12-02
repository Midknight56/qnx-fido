#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -euo pipefail
cd "$(dirname "$0")/.."
machine=${1:?usage: deploy.sh MACHINE}
qvm put "$machine" build/x86_64/devh-link.so build/x86_64/skeleton_client /tmp
qvm ssh "$machine" chmod 755 /tmp/skeleton_client
