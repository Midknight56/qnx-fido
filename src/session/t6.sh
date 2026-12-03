#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
cd "$(dirname "$0")/../.."
machine=${1:?usage: t6.sh MACHINE [LIBRARY_PREFIX]}
prefix=${2:-$HOME/.cache/keygate/7-E/install}
mode=${3:-session-test}
[[ $mode == session-test || $mode == touch-to-session || $mode == expiry ]] || exit 2
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u

fail() {
    echo "FAIL T6: $*" >&2
    exit 1
}

scratch=$(mktemp -d)
guest=/tmp/keygate-t6
install=/opt/keygate
store=/etc/keygate
module=devh-link-t6.so
driver=fido-hid-t6
bridge=
started=0
mounted=0
staged=0
installed=0
created_store=0
cleanup() {
    local rc=$?
    if [[ -n $bridge ]]; then
        kill "$bridge" 2>/dev/null || true
        wait "$bridge" 2>/dev/null || true
    fi
    if ((started)); then
        qvm sudo "$machine" slay -f "$driver" || true
        qvm sudo "$machine" "test ! -e /dev/fido/0" || rc=1
    fi
    if ((mounted)); then
        qvm sudo "$machine" umount "/dev/io-hid/$module" || rc=1
    fi
    if ((created_store)); then
        qvm sudo "$machine" "rm -f $store/credential $store/credential.lock $store/credential.next && rmdir $store" || rc=1
    fi
    if ((installed)); then
        qvm sudo "$machine" "rm -f $install/bin/keygate $install/bin/keygate.next $install/bin/session-launcher \
            $install/bin/service-clock $install/etc/service.policy.bin $install/var/audit.tsv && \
            rmdir $install/bin $install/etc $install/var $install" || rc=1
    fi
    if ((staged)); then
        qvm sudo "$machine" "rm -f $guest/$module $guest/$driver $guest/driver.log \
            $guest/keygate $guest/session-launcher $guest/service-clock $guest/service.policy.bin \
            $guest/presence $guest/transition $guest/t6_guest.sh $guest/t6_verifier \
            $guest/verifier-case $guest/commands $guest/session.out && rmdir $guest" || rc=1
    fi
    rm -rf -- "$scratch"
    if ((rc == 0)) && [[ $mode == session-test ]]; then
        echo 'PASS T6: timed service access and audit'
    fi
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

bash src/session/build.sh "$scratch" || fail 'session programs are not available'
port=$(qvm info "$machine" | sed -n 's/^serial_link_tcp=\([0-9]*\) .*/\1/p')
[[ -n $port ]] || fail 'serial link port missing'
bash src/keygate/build.sh "$scratch/keygate" "$prefix"
target=(qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -Iinclude -Isrc/fido-hid/core)
"${target[@]}" -fPIC -shared src/devh-link/link_module.c -o "$scratch/$module"
"${target[@]}" src/fido-hid/qnx/fido_hid.c src/fido-hid/core/ctaphid.c -lhiddi -o "$scratch/$driver"
"${target[@]}" src/libfido2-qnx/t4_presence.c -o "$scratch/presence"
"${target[@]}" probes/C5b/transition.c -lsecpol -o "$scratch/transition"
"${target[@]}" src/session/t6_verifier.c -o "$scratch/t6_verifier"
gcc -std=gnu11 -Wall -Wextra -Werror -Iinclude host/hidlinkd/main.c -o "$scratch/hidlinkd"

qvm sudo "$machine" "test ! -e $install && test ! -e $store && test ! -e /dev/fido/0" ||
    fail 'use a test guest with empty service and credential paths'
[[ $(qvm sudo "$machine" secpol -Q) == 'policy id:0' ]] ||
    fail 'use a test guest before loading a service policy'
qvm sudo "$machine" "mkdir -m 0755 $guest && chown qnxuser $guest"
staged=1
qvm put "$machine" "$scratch/$module" "$scratch/$driver" "$scratch/presence" \
    "$scratch/keygate" "$scratch/session-launcher" "$scratch/service-clock" \
    "$scratch/service.policy.bin" "$scratch/transition" "$scratch/t6_verifier" \
    src/session/t6_guest.sh "$guest"
qvm sudo "$machine" "chown 0 $guest $guest/* && chmod go-w $guest $guest/*"
qvm sudo "$machine" "mkdir -m 0755 $install"
installed=1
qvm sudo "$machine" "mkdir -m 0755 $install/bin $install/etc && mkdir -m 0700 $install/var && \
    cp $guest/session-launcher $guest/service-clock $install/bin && \
    chmod 0700 $install/bin/session-launcher && chmod 0755 $install/bin/service-clock && \
    cp $guest/service.policy.bin $install/etc && chmod 0444 $install/etc/service.policy.bin"
qvm sudo "$machine" mkdir -m 0700 "$store"
created_store=1
qvm sudo "$machine" "on -d $guest/$driver </dev/null >$guest/driver.log 2>&1"
started=1
if ! qvm sudo "$machine" on -W 8 -w /dev/fido/0; then
    qvm sudo "$machine" cat "$guest/driver.log"
    fail 'test driver did not register'
fi
qvm sudo "$machine" mount -T io-hid "$guest/$module"
mounted=1
printf '%s\n' normal > "$scratch/mode"
key=src/keygate/t5_key.py
if [[ $mode != session-test ]]; then
    key=host/hidlinkd/softkey.py
    export KEYGATE_TOUCH_LOG="$scratch/touches"
fi
"$scratch/hidlinkd" "$port" --softkey "$key" --touch-file "$scratch/mode" \
    > "$scratch/wire" 2>&1 &
bridge=$!
qvm sudo "$machine" "$guest/presence" present || fail 'test key did not attach'

qvm sudo "$machine" secpolpush "$install/etc/service.policy.bin"
if [[ $mode == touch-to-session ]]; then
    qvm sudo "$machine" sh "$guest/t6_guest.sh" enroll
    bash tests/target/t8_touch_to_session.sh --measure "$machine" "$KEYGATE_TOUCH_LOG"
    exit
fi
if [[ $mode == expiry ]]; then
    qvm sudo "$machine" sh "$guest/t6_guest.sh" enroll
    python3 -B tests/target/t9_expiry.py --measure "$machine"
    exit
fi
qvm sudo "$machine" sh "$guest/t6_guest.sh"
qvm ssh "$machine" "test ! -r $install/var/audit.tsv && test ! -x $install/bin/session-launcher" ||
    fail 'regular user can access private service files'
qvm sudo "$machine" cat "$install/var/audit.tsv" > "$scratch/audit.tsv"
qvm sudo "$machine" od -An -v -tu1 -j8 -N2 "$store/credential" > "$scratch/id-size"
qvm sudo "$machine" od -An -v -tu1 -j74 "$store/credential" > "$scratch/id-bytes"
python3 src/audit/render.py "$scratch/audit.tsv" "$scratch/audit.html"
python3 src/audit/t6_audit.py "$scratch/audit.tsv" "$scratch/audit.html" \
    "$scratch/id-size" "$scratch/id-bytes"
