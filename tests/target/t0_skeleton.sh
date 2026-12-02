#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -euo pipefail
cd "$(dirname "$0")/../.."
machine=${1:?usage: t0_skeleton.sh MACHINE}
sender=build/host/hidlinkd
if [[ ! -x $sender || ! -f build/x86_64/devh-link.so ]]; then
    echo "FAIL T0: link module and host sender must be built" >&2
    exit 1
fi
port=$(qvm info "$machine" | sed -n 's/^serial_link_tcp=\([0-9]*\) .*/\1/p')
[[ -n $port ]] || { echo "FAIL T0: serial link port missing"; exit 1; }
scratch=$(mktemp -d)
mounted=0
client=
cleanup() {
    if [[ -n $client ]]; then wait "$client" || true; fi
    if (( mounted )); then qvm sudo "$machine" umount /dev/io-hid/devh-link.so || return 1; fi
    rm -f "$scratch"/{input,client}
    rmdir "$scratch"
}
trap 'rc=$?; cleanup || rc=1; exit "$rc"' EXIT
bash scripts/deploy.sh "$machine"
qvm sudo "$machine" mount -T io-hid /tmp/devh-link.so
mounted=1
qvm sudo "$machine" /tmp/skeleton_client > "$scratch/client" 2>&1 &
client=$!
head -c 64 /dev/urandom > "$scratch/input"
expected=$(od -An -v -tx1 "$scratch/input" | tr -d ' \n')
{
    for ((n=0; n<180; n++)); do
        if grep -qx 'READY page=f1d0 usage=0001 bytes=64' "$scratch/client"; then
            cat "$scratch/input"
            exit 0
        fi
        kill -0 "$client" 2>/dev/null || break
        sleep 0.1
    done
    echo "FAIL T0: client never attached" >&2
    exit 1
} | timeout 25 "$sender" "$port" || { cat "$scratch/client"; exit 1; }
wait "$client" || { cat "$scratch/client"; exit 1; }
client=
echo "SENT $expected"
cat "$scratch/client"
grep -Fqx "RECEIVED $expected" "$scratch/client" || { echo "FAIL T0: payload differs"; exit 1; }
echo "PASS T0: all 64 bytes matched"
