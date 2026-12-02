#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
cd "$(dirname "$0")/../../.."
machine=${1:?usage: t2.sh MACHINE}
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u
scratch=$(mktemp -d)
cleanup() {
    qvm ssh "$machine" rm -f /tmp/devh-link-t2.so /tmp/t2_client || true
    rm -f "$scratch/devh-link-t2.so" "$scratch/t2_client"
    rmdir "$scratch"
}
trap cleanup EXIT
target=(qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -Iinclude)
"${target[@]}" -fPIC -shared src/devh-link/link_module.c -o "$scratch/devh-link-t2.so"
"${target[@]}" src/devh-link/tests/t2_client.c -lhiddi -o "$scratch/t2_client"
qvm put "$machine" "$scratch/devh-link-t2.so" "$scratch/t2_client" /tmp
python3 -u src/devh-link/tests/t2_peer.py "$machine"
