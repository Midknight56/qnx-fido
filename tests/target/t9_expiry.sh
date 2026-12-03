#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
cd "$(dirname "$0")/../.."

run_guest() {
    local state boot attempt
    for ((attempt = 0; attempt <= 15; attempt++)); do
        state=$(tools/qvm list)
        if awk -v name="$machine" '$1 == name && $2 == "active" { found = 1 }
            END { exit !found }' <<< "$state"; then
            echo "FAIL T9: $machine is already active" >&2
            return 1
        fi
        trap 'tools/qvm down "$machine"' EXIT
        trap 'exit 130' INT
        trap 'exit 143' TERM
        if boot=$(tools/qvm up "$machine" --serial-link 2>&1); then
            bash src/session/t6.sh "$machine" "${LIBRARY_PREFIX:-}" expiry
            return
        fi
        if [[ $boot == *"$machine is already up"* ]]; then
            trap - EXIT
        fi
        if [[ $boot != *"limit reached:"* ]]; then
            echo "FAIL T9: could not start $machine" >&2
            awk '/^qvm:/ && !/stopped while booting|did not answer ssh/' <<< "$boot" >&2
            return 1
        fi
        trap - EXIT
        echo "$boot" >&2
        if ((attempt < 15)); then
            sleep 120
        fi
    done
    return 1
}

if [[ ${1:-} =~ ^qnx-fido-g9-[1-9][0-9]*$ && $# == 1 ]]; then
    mkdir -p evidence/7-N
    (machine=$1; run_guest) | tee evidence/7-N/expiry-latency.txt
    exit "${PIPESTATUS[0]}"
fi
exec python3 -B tests/target/t9_expiry.py "$@"

