#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
set -u
cd "$(dirname "$0")/.." || exit 1
# T0 runs live. A planned row must keep the entry gate red.
machine=${1:-${QVM_MACHINE:-}}
red=0
echo '| Test | Check | Result |'
echo '| --- | --- | --- |'
if [[ -z $machine ]]; then
    echo '| T0 | 64 bytes from host to guest client | FAIL (machine name required) |'
    red=1
elif bash tests/target/t0_skeleton.sh "$machine" >&2; then
    echo '| T0 | 64 bytes from host to guest client | PASS |'
else
    echo '| T0 | 64 bytes from host to guest client | FAIL |'
    red=1
fi
gate_todo() {
    printf '| %s | %s | RED (planned) |\n' "$1" "$2"
    red=1
}
if bash src/fido-hid/core/test_ctaphid.sh >&2; then
    echo '| T1 | Host framing and channels | PASS |'
else
    echo '| T1 | Host framing and channels | FAIL |'
    red=1
fi
if bash host/hidlinkd/test.sh >&2; then
    echo '| BR | Host bridge answers INIT and PING with the software key | PASS |'
else
    echo '| BR | Host bridge answers INIT and PING with the software key | FAIL |'
    red=1
fi
if [[ -n $machine ]] && bash src/devh-link/tests/t2.sh "$machine" >&2; then
    echo '| T2 | 10000 report exchanges | PASS |'
else
    echo '| T2 | 10000 report exchanges | FAIL |'
    red=1
fi
if [[ -n $machine ]] && bash host/hidlinkd/test_idle_guest.sh "$machine" >&2; then
    echo '| IDLE | Software key stays registered for 30 idle seconds | PASS |'
else
    echo '| IDLE | Software key stays registered for 30 idle seconds | FAIL |'
    red=1
fi
if [[ -n $machine ]] && bash src/fido-hid/qnx/t3.sh "$machine" >&2; then
    echo '| T3 | Channel allocation and 1024 byte echo | PASS |'
else
    echo '| T3 | Channel allocation and 1024 byte echo | FAIL |'
    red=1
fi
if [[ -n $machine ]] && bash src/libfido2-qnx/build.sh >&2 && bash src/libfido2-qnx/t4.sh "$machine" >&2; then
    echo '| T4 | Key version info through the port | PASS |'
else
    echo '| T4 | Key version info through the port | FAIL |'
    red=1
fi
if [[ -n $machine ]] && bash src/keygate/t5.sh "$machine" >&2; then
    echo '| T5 | Local unlock and refusal cases | PASS |'
else
    echo '| T5 | Local unlock and refusal cases | FAIL |'
    red=1
fi
if [[ -n $machine ]] && bash src/session/t6.sh "$machine-t6" >&2; then
    echo '| T6 | Rights before, during and after a session | PASS |'
else
    echo '| T6 | Rights before, during and after a session | FAIL |'
    red=1
fi
if [[ -n $machine ]] && bash tests/target/t7.sh "$machine" >&2; then
    echo '| T7 | 100000 transactions, removal and lost replies | PASS |'
else
    echo '| T7 | 100000 transactions, removal and lost replies | FAIL |'
    red=1
fi
exit "$red"
