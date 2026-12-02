#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
cd "$(dirname "$0")/../.."
machine=${1:?usage: test_idle_guest.sh MACHINE}
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u

port=$(qvm info "$machine" | sed -n 's/^serial_link_tcp=\([0-9]*\) .*/\1/p')
[[ -n $port ]] || { echo "FAIL idle check: serial link port missing" >&2; exit 1; }
scratch=$(mktemp -d)
client_name=t2_client_7c2
module_name=devh-link-7c2.so
mounted=0
clients=()
bridge=

cleanup() {
    local rc=$?
    if (( ${#clients[@]} )); then
        QVM_TIMEOUT=10 qvm sudo "$machine" slay -f "$client_name" >/dev/null 2>&1 || true
        for pid in "${clients[@]}"; do wait "$pid" || true; done
    fi
    if [[ -n $bridge ]]; then
        kill "$bridge" 2>/dev/null || true
        wait "$bridge" || true
    fi
    if (( mounted )); then
        qvm sudo "$machine" umount "/dev/io-hid/$module_name" || rc=1
    fi
    qvm ssh "$machine" rm -f "/tmp/$client_name" "/tmp/$module_name" || rc=1
    rm -f "$scratch/$client_name" "$scratch/$module_name" "$scratch"/{first,second,bridge}
    rmdir "$scratch"
    exit "$rc"
}
trap cleanup EXIT

expect_line() {
    local line=$1 log=$2 pid=$3
    for ((attempt=0; attempt<100; ++attempt)); do
        if grep -qx "$line" "$log"; then return; fi
        kill -0 "$pid" 2>/dev/null || break
        sleep 0.1
    done
    cat "$log" >&2
    echo "FAIL idle check: did not see $line" >&2
    return 1
}

cp build/x86_64/devh-link.so "$scratch/$module_name"
qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -Iinclude \
    src/devh-link/tests/t2_client.c -lhiddi -o "$scratch/$client_name"
qvm put "$machine" "$scratch/$module_name" "$scratch/$client_name" /tmp
qvm sudo "$machine" mount -T io-hid "/tmp/$module_name"
mounted=1
QVM_TIMEOUT=60 qvm sudo "$machine" "/tmp/$client_name" > "$scratch/first" 2>&1 &
clients+=("$!")
expect_line WAITING "$scratch/first" "${clients[0]}"
build/host/hidlinkd "$port" --softkey host/hidlinkd/softkey.py > "$scratch/bridge" 2>&1 &
bridge=$!
expect_line 'READY 1' "$scratch/first" "${clients[0]}"
echo "PASS idle check: first client attached"

sleep 30
QVM_TIMEOUT=15 qvm sudo "$machine" "/tmp/$client_name" > "$scratch/second" 2>&1 &
clients+=("$!")
expect_line 'READY 1' "$scratch/second" "${clients[1]}"
kill -0 "$bridge"
kill -0 "${clients[0]}"
if grep -Eq '^(REMOVED|FAIL)|^READY [2-9]' "$scratch/first"; then
    cat "$scratch/first" >&2
    exit 1
fi
echo "PASS idle check: device stayed registered and a second client attached after 30 idle seconds"
