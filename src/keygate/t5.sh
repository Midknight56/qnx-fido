#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
cd "$(dirname "$0")/../.."
machine=${1:?usage: t5.sh MACHINE [LIBRARY_PREFIX]}
prefix=${2:-$HOME/.cache/keygate/7-E/install}
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u

fail() {
    echo "FAIL T5: $*" >&2
    exit 1
}

port=$(qvm info "$machine" | sed -n 's/^serial_link_tcp=\([0-9]*\) .*/\1/p')
[[ -n $port ]] || fail "serial link port missing"
scratch=$(mktemp -d)
guest=/tmp/keygate-t5
store=$guest/store
command=$guest/keygate
module=devh-link-t5.so
driver=fido-hid-t5
bridge=
started=0
mounted=0
created=0

cleanup() {
    local rc=$?
    if [[ -n $bridge ]]; then
        kill "$bridge" 2>/dev/null || true
        wait "$bridge" 2>/dev/null || true
    fi
    if ((started)); then
        qvm sudo "$machine" slay -f "$driver" || true
        if ! qvm sudo "$machine" "test ! -e /dev/fido/0"; then
            echo "FAIL T5: test driver left its device path registered" >&2
            rc=1
        fi
    fi
    if ((mounted)); then
        if ! qvm sudo "$machine" umount "/dev/io-hid/$module"; then
            echo "FAIL T5: test module cleanup" >&2
            rc=1
        fi
    fi
    if ((created)); then
        qvm sudo "$machine" "test ! -d $store/credential.next || rmdir $store/credential.next" || rc=1
        qvm sudo "$machine" "rm -f $guest/$module $guest/$driver $guest/driver.log \
            $command $guest/presence $guest/session $guest/session.saved \
            $guest/credential.saved $store/credential $store/credential.lock $store/credential.next && \
            rmdir $store $guest" || rc=1
    fi
    rm -rf -- "$scratch"
    if ((rc == 0)); then
        echo "PASS T5: all local verification checks"
    fi
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

bash src/keygate/build.sh "$scratch/keygate" "$prefix" || fail "could not build keygate"
target=(qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -Iinclude -Isrc/fido-hid/core)
"${target[@]}" -fPIC -shared src/devh-link/link_module.c -o "$scratch/$module"
"${target[@]}" src/fido-hid/qnx/fido_hid.c src/fido-hid/core/ctaphid.c -lhiddi -o "$scratch/$driver"
"${target[@]}" src/libfido2-qnx/t4_presence.c -o "$scratch/presence"
gcc -std=gnu11 -Wall -Wextra -Werror -Iinclude host/hidlinkd/main.c -o "$scratch/hidlinkd"

# The test program directory allows uploads. Its root owned store stays private.
qvm sudo "$machine" "mkdir -m 0755 $guest && chown qnxuser $guest"
created=1
qvm sudo "$machine" mkdir -m 0700 "$store"
qvm put "$machine" "$scratch/keygate" "$scratch/$module" "$scratch/$driver" "$scratch/presence" "$guest"
qvm sudo "$machine" "chown 0 $guest $command $guest/$module $guest/$driver $guest/presence"
qvm sudo "$machine" "on -d $guest/$driver </dev/null >$guest/driver.log 2>&1"
started=1
qvm sudo "$machine" on -W 8 -w /dev/fido/0 || fail "test driver did not register"
qvm sudo "$machine" mount -T io-hid "$guest/$module"
mounted=1

set_mode() {
    printf '%s\n' "$1" > "$scratch/mode.next"
    mv "$scratch/mode.next" "$scratch/mode"
}
set_mode normal
"$scratch/hidlinkd" "$port" --softkey src/keygate/t5_key.py --touch-file "$scratch/mode" \
    > "$scratch/wire" 2>&1 &
bridge=$!
qvm sudo "$machine" "$guest/presence" present || fail "test key did not attach"

counter_is() {
    local bytes
    bytes=$(qvm sudo "$machine" od -An -tu1 -j4 -N4 "$store/credential")
    # od pads each number with spaces.
    [[ ${bytes// /} == "000$1" ]] || fail "unexpected stored counter: $bytes"
}

guest_stdout=$scratch/stdout
guest_stderr=$scratch/stderr
verify() {
    qvm sudo "$machine" "$command" verify "$store" > "$guest_stdout" 2> "$guest_stderr"
}

grant() {
    local line
    line=$(cat "$guest_stdout")
    [[ $line =~ ^VERIFIED\ ([0-9a-f]{64})$ ]] || fail "invalid verifier handoff"
    qvm sudo "$machine" "echo $line > $guest/session"
}

expect_refusal() {
    local label=$1 expected=$2 status=0
    shift 2
    "$@" || status=$?
    if [[ $status != 1 || -s $guest_stdout ]] || ! grep -Fxq "$expected" "$guest_stderr"; then
        cat "$guest_stdout" "$guest_stderr" >&2
        fail "$label did not produce the expected refusal (exit $status)"
    fi
    qvm sudo "$machine" "cmp $store/credential $guest/credential.saved && \
        cmp $guest/session $guest/session.saved" || fail "$label changed stored or session state"
    printf 'PASS T5: %s refused. Credential and session unchanged.\n' "$label"
}

qvm sudo "$machine" "$command" enroll "$store"
read -r mode _ owner _ <<< "$(qvm sudo "$machine" ls -ln "$store/credential")"
[[ $owner == 0 && $mode == -rw------- ]] || fail "credential permissions"
counter_is 0
echo "PASS T5: enrolled one key. Credential belongs to root."

verify || { cat "$guest_stderr" >&2; fail "fresh unlock"; }
grant
counter_is 1
qvm sudo "$machine" "cp $store/credential $guest/credential.saved && \
    cp $guest/session $guest/session.saved"
echo "PASS T5: fresh unlock verified. Stored counter rose to 1."

set_mode different
expect_refusal "different key" "Refused: key did not answer" verify
set_mode wrong_signer
expect_refusal "wrong public key" "Refused: signature" verify
set_mode capture
expect_refusal "withheld answer" "Refused: key did not answer" verify
set_mode replay
expect_refusal "prior answer with a higher counter" "Refused: signature" verify
set_mode bad_counter
expect_refusal "signed counter equal to the stored counter" "Refused: counter" verify
set_mode no_touch
expect_refusal "signed answer without touch" "Refused: touch" verify

set_mode normal
qvm sudo "$machine" mkdir -m 0700 "$store/credential.next"
expect_refusal "credential update failure" "Refused: could not save credential" verify
qvm sudo "$machine" rmdir "$store/credential.next"
qvm sudo "$machine" "echo partial > $store/credential.next"

verify || { cat "$guest_stderr" >&2; fail "unlock after refusals"; }
grant
counter_is 7
qvm sudo "$machine" cmp "$guest/session" "$guest/session.saved"
qvm sudo "$machine" "test ! -e $store/credential.next"
echo "PASS T5: same key verified again and replaced a partial write. Stored counter rose to 7."
