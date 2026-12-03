#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
set -eo pipefail
cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.."

fail() { printf 'FAIL: %s\n' "$1" >&2; exit 1; }
pass() { printf 'PASS: %s\n' "$1"; }

machine=
if [[ ${1:-} == --guest ]]; then
    machine=${2:-}
    [[ $machine =~ ^qnx-fido-g1-[0-9]+$ ]] || fail 'Use --guest qnx-fido-g1-N.'
    shift 2
fi
[[ $# -le 1 && ${1:-} != --* ]] || fail 'Use check.sh [--guest qnx-fido-g1-N] [source].'
lab=codelab/log-in-to-a-qnx-device-with-a-security-key
reader=${1:-$lab/solution/link_lab.c}
[[ -f $reader ]] || fail 'The reader source file is missing.'

scratch=$(mktemp -d)
bridge=
owned_guest=
starting_guest=
export PATH="$PWD/tools:$PATH"
guest_state() {
    qvm list | awk -v name="$machine" '$1 == name { print $2 }'
}
cleanup() {
    local result=$? status
    if [[ -n $bridge ]]; then
        kill "$bridge" 2>/dev/null || true
        wait "$bridge" 2>/dev/null || true
    fi
    if [[ -n $starting_guest ]] && ! grep -q 'is already up' "$scratch/start.log" &&
        status=$(guest_state) && [[ $status == active ]]; then
        owned_guest=1
    fi
    if [[ -n $owned_guest ]]; then
        if qvm down "$machine" >/dev/null 2>&1 && status=$(guest_state) &&
            [[ $status == inactive || -z $status ]]; then
            pass 'Fresh guest stopped.'
        else
            printf 'FAIL: Could not confirm the test guest stopped.\n' >&2
            result=1
        fi
    fi
    rm -rf -- "$scratch"
    exit "$result"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

# Keep the tested serial code and replace just its registration and report code.
python3 - "$reader" "$scratch/link_lab_module.c" <<'PY'
from pathlib import Path
import re
import sys

reader = Path(sys.argv[1]).read_text(encoding="utf-8")
code = re.sub(r'/\*.*?\*/|//[^\n]*|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'', ' ', reader, flags=re.S)
checks = {
    "Module entry": [r'\bio_hid_dll_entry\s*=', r'\.init\s*=\s*link_init\b',
                     r'\.shutdown\s*=\s*link_shutdown\b'],
    "Device attach": [r'\.client_attach\s*=\s*client_changed\b',
                      r'\.client_detach\s*=\s*client_changed\b', r'->\s*reg\s*\('],
    "Report path": [r'\.report_write\s*=\s*write_report\b',
                    r'->\s*get_buffer\s*\(', r'->\s*send_report\s*\('],
}
complete = True
for step, patterns in checks.items():
    if all(re.search(pattern, code) for pattern in patterns):
        print(f"PASS: {step}.")
    else:
        print(f"FAIL: {step}. Fill in this section of link_lab.c.")
        complete = False
if not complete:
    sys.exit(1)

source = Path("src/devh-link/link_module.c").read_text(encoding="utf-8")
markers = (
    "static io_hid_registrant_funcs_t callbacks = {", "static void set_writable(",
    "static int register_device(", "static int reset_input(",
    "io_hid_dll_entry_t io_hid_dll_entry = {",
)
if any(source.count(marker) != 1 for marker in markers):
    sys.exit("FAIL: The serial support source has changed. Check the module boundaries.")
table, lifetime, register, read_link, entry = map(source.index, markers)
if not table < lifetime < register < read_link < entry:
    sys.exit("FAIL: The serial support source has changed. Check the module order.")
Path(sys.argv[2]).write_text(
    source[:table] + source[lifetime:register]
    + "static int register_device(void *module, const uint8_t *payload);\n"
      "static int send_input(const uint8_t *payload);\n\n"
    + source[read_link:entry]
    + f'\n#line 1 "link_lab.c"\n{reader}\n', encoding="utf-8",
)
PY

if [[ -z ${QNX_TARGET:-} ]]; then
    kit=${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh
    [[ -r $kit ]] && source "$kit" >/dev/null || fail 'Load the QNX kit environment.'
fi
set -u
target=(qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -Iinclude -Isrc/fido-hid/core)
"${target[@]}" -fPIC -shared "$scratch/link_lab_module.c" -o "$scratch/devh-link.so" ||
    fail 'The reader module did not compile.'
pass 'The reader module compiled.'

if [[ -z $machine ]]; then
    printf 'Guest check: run later.\n'
    exit 0
fi

"${target[@]}" src/fido-hid/qnx/fido_hid.c src/fido-hid/core/ctaphid.c -lhiddi -o "$scratch/fido-hid" &&
    "${target[@]}" src/libfido2-qnx/t4_presence.c -o "$scratch/presence" &&
    "${target[@]}" codelab/version_request.c -o "$scratch/version_request" &&
    gcc -std=gnu11 -Wall -Wextra -Werror -Iinclude host/hidlinkd/main.c -o "$scratch/hidlinkd" ||
    fail 'Could not build the lab support programs.'
pass 'Lab support programs compiled.'

state=${QVM_STATE:-$HOME/qvm}
mkdir -p -- "$state"
exec 8>"$state/.$machine.codelab.lock"
flock -n 8 || fail 'A check is already using this guest name.'
status=$(guest_state) || fail 'Could not read the guest list.'
[[ $status != active ]] || fail 'Choose a free guest name.'
for ((attempt = 1; ; ++attempt)); do
    starting_guest=1
    if qvm up "$machine" --serial-link 8>&- >"$scratch/start.log" 2>&1; then
        owned_guest=1
        starting_guest=
        break
    fi
    if ! grep -q '^qvm: limit reached:' "$scratch/start.log"; then
        fail 'Could not prepare a fresh test guest.'
    fi
    starting_guest=
    (( attempt < 16 )) || fail 'The test guest pool is full.'
    sleep 120
done
port=$(qvm info "$machine" | sed -n 's/^serial_link_tcp=\([0-9][0-9]*\) .*/\1/p')
[[ $port =~ ^[0-9]+$ ]] || fail 'The serial link port is missing.'
pass 'Fresh guest ready.'

root=(qvm sudo "$machine")
stage=/tmp/keygate-lab
if ! qvm ssh "$machine" "mkdir -m 0755 $stage" ||
    ! qvm put "$machine" "$scratch/devh-link.so" "$scratch/fido-hid" \
        "$scratch/presence" "$scratch/version_request" "$stage" ||
    ! "${root[@]}" "chown 0 $stage $stage/*"; then
    fail 'Could not copy the lab files into the guest.'
fi
pass 'Lab files copied.'
"${root[@]}" "on -d $stage/fido-hid </dev/null >$stage/driver.log 2>&1" &&
    "${root[@]}" 'on -W 8 -w /dev/fido/0' || fail 'The lab device did not appear.'
pass '/dev/fido/0 appeared.'
"${root[@]}" "mount -T io-hid $stage/devh-link.so" || fail 'Could not load the reader module.'
pass 'Reader module loaded.'

"$scratch/hidlinkd" "$port" --softkey host/hidlinkd/softkey.py \
    8>&- </dev/null >"$scratch/bridge.log" 2>&1 &
bridge=$!
"${root[@]}" "$stage/presence present" >/dev/null 2>&1 || fail 'The software key did not attach.'
pass 'Software key attached.'
"${root[@]}" "$stage/version_request" || fail 'The software key version reply did not match.'
