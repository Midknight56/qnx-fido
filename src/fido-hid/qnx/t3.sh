#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
cd "$(dirname "$0")/../../.."
machine=${1:?usage: t3.sh MACHINE [baseline]}
mode=${2:-run}
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u
scratch=$(mktemp -d)
started=0
cleanup() {
    if ((started)); then
        qvm sudo "$machine" slay -f fido-hid-t3 >/dev/null 2>&1 || true
    fi
    qvm sudo "$machine" rm -f /tmp/devh-link-t3.so /tmp/t3_client /tmp/fido-hid-t3 \
        /tmp/keygate-t3-release /tmp/keygate-t3-driver.log || true
    rm -f "$scratch/devh-link-t3.so" "$scratch/t3_client" "$scratch/fido-hid-t3"
    rmdir "$scratch"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
target=(qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -Iinclude -Isrc/fido-hid/core)
"${target[@]}" src/fido-hid/qnx/t3_client.c -o "$scratch/t3_client"
qvm put "$machine" "$scratch/t3_client" /tmp
qvm sudo "$machine" /tmp/t3_client missing
if [[ $mode == baseline ]]; then
    qvm sudo "$machine" /tmp/t3_client
    exit
fi
"${target[@]}" -fPIC -shared src/devh-link/link_module.c -o "$scratch/devh-link-t3.so"
"${target[@]}" src/fido-hid/qnx/fido_hid.c src/fido-hid/core/ctaphid.c -lhiddi -o "$scratch/fido-hid-t3"
qvm put "$machine" "$scratch/devh-link-t3.so" "$scratch/fido-hid-t3" /tmp
started=1
qvm sudo "$machine" 'on -d /tmp/fido-hid-t3 </dev/null >/tmp/keygate-t3-driver.log 2>&1'
if qvm sudo "$machine" on -W 8 -w /dev/fido/0; then
    python3 -u src/fido-hid/qnx/t3_peer.py "$machine"
else
    qvm sudo "$machine" cat /tmp/keygate-t3-driver.log
    echo "FAIL T3: driver did not register the device path" >&2
    exit 1
fi
