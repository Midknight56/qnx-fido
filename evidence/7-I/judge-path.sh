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
named_guest=0

stop_bridge() {
    trace kill "$bridge"
    kill "$bridge" 2>/dev/null || true
    wait "$bridge" 2>/dev/null || true
    bridge=
}

cleanup() {
    local status=$?
    if [[ -n $bridge ]]; then stop_bridge; fi
    if ((named_guest)); then
        run qvm down "$machine"
        if systemctl is-active --quiet "qvm-$machine"; then status=1; fi
    elif [[ -n $emulator ]]; then
        trace kill "$emulator"
        kill "$emulator" 2>/dev/null || true
        wait "$emulator" 2>/dev/null || true
    fi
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
    [[ $machine =~ ^[a-z0-9][a-z0-9-]{0,30}$ ]] || fail 'invalid machine name'
    if systemctl is-active --quiet "qvm-$machine"; then fail 'machine name is in use'; fi
    named_guest=1
    run_start=(env "QVM_IMG=$image" qvm up "$machine" --serial-link --qemu "$qemu")
    trace "${run_start[@]}"
    for ((attempt=1; ; ++attempt)); do
        if "${run_start[@]}" > "$scratch/start.log" 2>&1; then break; fi
        if ! grep -q '^qvm: limit reached:' "$scratch/start.log" || ((attempt == 16)); then
            sed -n '/^qvm: limit reached:/p' "$scratch/start.log" >&2
            fail 'could not start the named test guest'
        fi
        echo 'Named guest pool is full. Waiting for a slot.' >&2
        sleep 120
    done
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
