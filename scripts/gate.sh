#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
# Entry gate. Each guest row runs on its own fresh machine, started here and stopped after the row.
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -u
cd "$(dirname "$0")/.." || exit 1
base=${1:-${QVM_MACHINE:-}}
red=0
echo '| Test | Check | Result |'
echo '| --- | --- | --- |'

row() { # row ID CHECK COMMAND...
    local id=$1 check=$2; shift 2
    if "$@" >&2; then
        echo "| $id | $check | PASS |"
    else
        echo "| $id | $check | FAIL |"
        red=1
    fi
}

fresh_up() { # fresh_up NAME: a new machine with the serial link; waits for a free slot, never raises the limit
    local name=$1 log
    log=$(mktemp)
    qvm down "$name" >/dev/null 2>&1 || :
    for attempt in $(seq 1 30); do
        if qvm up "$name" --serial-link >"$log" 2>&1; then rm -f "$log"; return 0; fi
        if grep -q 'limit reached' "$log"; then
            echo "Machine pool is full. Waiting for a free slot." >&2
            sleep 60
        else
            tail -3 "$log" >&2
            qvm down "$name" >/dev/null 2>&1 || :
            sleep 10
        fi
    done
    rm -f "$log"
    return 1
}

guest_row() { # guest_row ID CHECK SCRIPT: SCRIPT gets the fresh machine name as its only argument
    local id=$1 check=$2 script=$3 name
    if [[ -z $base ]]; then
        echo "| $id | $check | FAIL (machine name required) |"
        red=1
        return
    fi
    name="$base-$(tr '[:upper:]' '[:lower:]' <<<"$id")"
    if fresh_up "$name"; then
        row "$id" "$check" bash "$script" "$name"
        qvm down "$name" >/dev/null 2>&1 || :
    else
        echo "| $id | $check | FAIL (no machine) |"
        red=1
    fi
}

guest_row T0 '64 bytes from host to guest client' tests/target/t0_skeleton.sh
row T1 'Host framing and channels' bash src/fido-hid/core/test_ctaphid.sh
row BR 'Host bridge answers INIT and PING with the software key' bash host/hidlinkd/test.sh
guest_row T2 '10000 report exchanges' src/devh-link/tests/t2.sh
guest_row IDLE 'Software key stays registered for 30 idle seconds' host/hidlinkd/test_idle_guest.sh
guest_row T3 'Channel allocation and 1024 byte echo' src/fido-hid/qnx/t3.sh
bash src/libfido2-qnx/build.sh >&2 || red=1
guest_row T4 'Key version info through the port' src/libfido2-qnx/t4.sh
guest_row T5 'Local unlock and refusal cases' src/keygate/t5.sh
guest_row T6 'Rights before, during and after a session' src/session/t6.sh
guest_row T7 '100000 transactions, removal and lost replies' tests/target/t7.sh
exit "$red"