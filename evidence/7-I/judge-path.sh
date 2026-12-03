#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -euo pipefail
repo=$(cd "$(dirname "$0")/../.." && pwd -P)
scratch=$(mktemp -d)
machine=${QVM_MACHINE:-}
image=${KEYGATE_IMAGE:-$HOME/qsti/qemu/output}
qemu=/usr/bin/qemu-system-x86_64
ssh_port=${SSH_PORT:-2222}
link_port=${LINK_PORT:-2225}
guest=/tmp/keygate-judge
bridge=
emulator=
machines=()

stop_bridge() {
    trace kill "$bridge"
    kill "$bridge" 2>/dev/null || true
    wait "$bridge" 2>/dev/null || true
    bridge=
}

stop_emulator() {
    trace kill "$emulator"
    kill "$emulator" 2>/dev/null || true
    wait "$emulator" 2>/dev/null || true
    emulator=
}

cleanup() {
    local status=$? name
    if [[ -n $bridge ]]; then stop_bridge; fi
    for name in "${machines[@]}"; do
        run qvm down "$name" || status=1
        if systemctl is-active --quiet "qvm-$name"; then status=1; fi
    done
    if [[ -n $emulator ]]; then stop_emulator; fi
    rm -rf -- "$scratch"
    exit "$status"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

trace() { printf '+ %q' "$1" >&2; shift; printf ' %q' "$@" >&2; printf '\n' >&2; }
run() { trace "$@"; "$@"; }
logged() {
    trace "$@"
    if ! "$@" > "$scratch/command.log" 2>&1; then
        cat "$scratch/command.log" >&2
        return 1
    fi
}
fail() { printf 'FAIL judge path: %s\n' "$*" >&2; exit 1; }

machine_up() { # machine_up NAME: a fresh named test machine with a second serial port
    local name=$1 attempt
    [[ $name =~ ^[a-z0-9][a-z0-9-]{0,30}$ ]] || fail 'invalid machine name'
    if systemctl is-active --quiet "qvm-$name"; then fail 'machine name is in use'; fi
    local start=(env "QVM_IMG=$image" qvm up "$name" --serial-link --qemu "$qemu")
    trace "${start[@]}"
    for ((attempt=1; ; ++attempt)); do
        if "${start[@]}" > "$scratch/start.log" 2>&1; then break; fi
        if ! grep -q '^qvm: limit reached:' "$scratch/start.log" || ((attempt == 16)); then
            sed -n '/^qvm: limit reached:/p' "$scratch/start.log" >&2
            fail 'could not start the named test guest'
        fi
        echo 'Named guest pool is full. Waiting for a slot.' >&2
        sleep 120
    done
    machines+=("$name")
}

machine_down() {
    local kept=() name
    run qvm down "$1"
    for name in "${machines[@]}"; do [[ $name == "$1" ]] || kept+=("$name"); done
    machines=("${kept[@]}")
}

[[ $($qemu --version | sed -n '1s/^QEMU emulator version \([^ ]*\).*/\1/p') == 8.2.2 ]] ||
    fail 'this path uses QEMU 8.2.2'
echo 'QEMU 8.2.2'
source_repo=$repo
if ! git -C "$repo" rev-parse --git-dir >/dev/null 2>&1; then
    gitdir=$(sed -n 's/^gitdir: //p' "$repo/.git")
    [[ $gitdir =~ ^[A-Za-z]:/ ]] || fail 'could not read the checkout Git directory'
    gitdir=$(wslpath -u "$gitdir")
    source_repo=$scratch/source.bundle
    run git --git-dir="$gitdir" bundle create "$source_repo" HEAD
fi
run git -c advice.detachedHead=false clone --quiet --no-local "$source_repo" "$scratch/checkout"
run cd "$scratch/checkout"
run git rev-parse --short HEAD
trace source ~/qnx800/qnxsdp-env.sh
set +u
source ~/qnx800/qnxsdp-env.sh > "$scratch/sdk.log" 2>&1
set -u
run bash scripts/build.sh
logged bash src/libfido2-qnx/build.sh "$scratch/libraries"
run bash src/keygate/build.sh "$scratch/keygate" "$scratch/libraries/install"
run qcc -Vgcc_ntox86_64 -Iinclude src/libfido2-qnx/t4_presence.c -o "$scratch/presence"
echo 'Project and both libraries built'

if [[ -n $machine ]]; then
    machine_up "$machine"
    link_port=$(run qvm info "$machine" | sed -n 's/^serial_link_tcp=\([0-9]*\) .*/\1/p')
    [[ -n $link_port ]] || fail 'serial link port missing'
    root=(qvm sudo "$machine")
    upload=(qvm put "$machine")
else
    [[ -r $image/disk-qemu && -r $image/ifs.bin ]] || fail 'set KEYGATE_IMAGE to the Quick Start output folder'
    trace env "QEMU=$qemu" "SSH_PORT=$ssh_port" "LINK_PORT=$link_port" bash scripts/run-qemu.sh "$image"
    QEMU=$qemu SSH_PORT=$ssh_port LINK_PORT=$link_port bash scripts/run-qemu.sh "$image" \
        </dev/null > "$scratch/console.log" 2>&1 &
    emulator=$!
    options=(-o StrictHostKeyChecking=no -o UserKnownHostsFile=/dev/null -o LogLevel=ERROR -o ConnectTimeout=2)
    # Disposable guest uses the stock image account.
    remote=(sshpass -p qnxuser ssh -n "${options[@]}" -p "$ssh_port" qnxuser@127.0.0.1)
    for ((attempt=1; ; ++attempt)); do
        kill -0 "$emulator" 2>/dev/null || fail 'guest launcher stopped. Check the image path and port availability.'
        if "${remote[@]}" true >/dev/null 2>&1; then break; fi
        ((attempt < 60)) || fail 'could not connect to the test guest'
        sleep 1
    done
    root=(guest_root)
    upload=(guest_upload)
fi
echo 'Fresh guest ready'

guest_root() { "${remote[@]}" "echo qnxuser | sudo -S -p '' sh -c '$*'"; }
guest_upload() {
    local destination=${@: -1}
    sshpass -p qnxuser scp -q "${options[@]}" -P "$ssh_port" "${@:1:$#-1}" "qnxuser@127.0.0.1:$destination"
}
start_key() {
    local command=(build/host/hidlinkd "$link_port" --softkey host/hidlinkd/softkey.py)
    trace "${command[@]}"
    "${command[@]}" > "$scratch/bridge.log" 2>&1 &
    bridge=$!
    run "${root[@]}" "$guest/presence present"
}

run "${root[@]}" "mkdir -m 0755 $guest && chown qnxuser $guest"
run "${upload[@]}" build/x86_64/devh-link.so build/x86_64/fido-hid \
    "$scratch/keygate" "$scratch/presence" "$guest"
run "${root[@]}" "chown 0 $guest $guest/* && mkdir -m 0700 $guest/first $guest/second"
run "${root[@]}" "on -d $guest/fido-hid </dev/null >$guest/driver.log 2>&1"
run "${root[@]}" 'on -W 8 -w /dev/fido/0'
run "${root[@]}" "mount -T io-hid $guest/devh-link.so"

start_key
run "${root[@]}" "$guest/keygate enroll $guest/first"
echo 'PASS judge path: first software key enrolled'
verified=$(run "${root[@]}" "$guest/keygate verify $guest/first")
[[ $verified =~ ^VERIFIED\ [0-9a-f]{64}$ ]] || fail 'invalid verification result'
printf '%s\n' "$verified"
echo 'PASS judge path: enrolled key accepted for unlock'

stop_bridge
run "${root[@]}" "$guest/presence absent"
start_key
run "${root[@]}" "$guest/keygate enroll $guest/second"
echo 'PASS judge path: different software key enrolled in a separate store'
status=0
trace "${root[@]}" "$guest/keygate verify $guest/first"
"${root[@]}" "$guest/keygate verify $guest/first" > "$scratch/refusal.out" 2> "$scratch/refusal.err" || status=$?
cat "$scratch/refusal.out" "$scratch/refusal.err"
[[ $status == 1 && ! -s $scratch/refusal.out ]] || fail 'expected refusal with exit 1 and empty output'
grep -Fxq 'Refused: key did not answer' "$scratch/refusal.err" || fail 'unexpected refusal reason'
echo 'PASS judge path: different key refused with exit 1'

# Timed session: the session check runs on its own fresh guest, with the libraries built above.
stop_bridge
if [[ -n $machine ]]; then machine_down "$machine"; else stop_emulator; fi
session_machine=${QVM_SESSION_MACHINE:-${machine:-keygate-judge}-session}
machine_up "$session_machine"
echo 'Fresh guest ready for the timed session'
trace bash src/session/t6.sh "$session_machine" "$scratch/libraries/install"
bash src/session/t6.sh "$session_machine" "$scratch/libraries/install" 2>&1 | tee "$scratch/session.log"
session_step() {
    grep -Fxq "PASS T6: $1" "$scratch/session.log" || fail "missing session step: $1"
    echo "PASS judge path: $2"
}
session_step 'locked clock refused and locked type could not select unlocked' \
    'clock request refused before unlock'
session_step 'live tool and child, clock allowed with verified key' \
    'clock request allowed inside the verified session'
session_step 'expiry removed tool and child, next clock request refused' \
    'session expired, service tool gone and the next clock request refused'
session_step '14 audit rows and page match the attempts and enrolled key digest' \
    'audit log matches every attempt'
