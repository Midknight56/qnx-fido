#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
cd "$(dirname "$0")/../.."
machine=${1:?usage: t4.sh MACHINE [LIBRARY_PREFIX]}
prefix=${2:-$HOME/.cache/keygate/7-E/install}
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u

port=$(qvm info "$machine" | sed -n 's/^serial_link_tcp=\([0-9]*\) .*/\1/p')
[[ -n $port ]] || { echo "FAIL T4: serial link port missing" >&2; exit 1; }
scratch=$(mktemp -d)
module=devh-link-t4.so
driver=fido-hid-t4
guest_log=/tmp/keygate-t4-driver.log
started=0
mounted=0
copied=0
bridge=

cleanup() {
    local rc=$?
    if [[ -n $bridge ]]; then
        kill "$bridge" 2>/dev/null || true
        wait "$bridge" || true
    fi
    if ((started)); then
        qvm sudo "$machine" slay -f "$driver" || true
        if ! qvm sudo "$machine" "test ! -e /dev/fido/0"; then
            echo "FAIL T4: test driver left its device path registered" >&2
            rc=1
        fi
    fi
    if ((mounted)); then
        qvm sudo "$machine" umount "/dev/io-hid/$module" || rc=1
    fi
    if ((copied)); then
        qvm sudo "$machine" rm -f "/tmp/$module" "/tmp/$driver" \
            /tmp/keygate-t4-info /tmp/keygate-t4-presence "$guest_log" || rc=1
    fi
    rm -f "$scratch"/{"$module","$driver",keygate-t4-info,keygate-t4-presence,hidlinkd,wire}
    rmdir "$scratch"
    exit "$rc"
}
trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

target=(qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -Iinclude -Isrc/fido-hid/core)
sdk_lib="$QNX_TARGET/x86_64/usr/lib"
"${target[@]}" -I "$prefix/include" src/libfido2-qnx/info.c \
    "$prefix/lib/libfido2.a" "$prefix/lib/libcbor.a" \
    "$sdk_lib/libcrypto.so.3" "$sdk_lib/libz.a" -o "$scratch/keygate-t4-info"
"${target[@]}" src/libfido2-qnx/t4_presence.c -o "$scratch/keygate-t4-presence"
"${target[@]}" -fPIC -shared src/devh-link/link_module.c -o "$scratch/$module"
"${target[@]}" src/fido-hid/qnx/fido_hid.c src/fido-hid/core/ctaphid.c -lhiddi -o "$scratch/$driver"
gcc -std=gnu11 -Wall -Wextra -Werror -Iinclude host/hidlinkd/main.c -o "$scratch/hidlinkd"

copied=1
qvm put "$machine" "$scratch/$module" "$scratch/$driver" \
    "$scratch/keygate-t4-info" "$scratch/keygate-t4-presence" /tmp
qvm sudo "$machine" "on -d /tmp/$driver </dev/null >$guest_log 2>&1"
started=1
if ! qvm sudo "$machine" on -W 8 -w /dev/fido/0; then
    qvm sudo "$machine" cat "$guest_log"
    exit 1
fi
qvm sudo "$machine" /tmp/keygate-t4-presence absent
if missing=$(qvm sudo "$machine" /tmp/keygate-t4-info 2>&1); then
    echo "FAIL T4: library opened a device without a key" >&2
    exit 1
fi
printf '%s\n' "$missing"
grep -q '^Open /dev/fido/0: FIDO_ERR_' <<< "$missing"
echo "PASS T4: library rejected the missing key"

qvm sudo "$machine" mount -T io-hid "/tmp/$module"
mounted=1
"$scratch/hidlinkd" "$port" --softkey src/libfido2-qnx/t4_key.py > "$scratch/wire" 2>&1 &
bridge=$!
if ! qvm sudo "$machine" /tmp/keygate-t4-presence present; then
    cat "$scratch/wire" >&2
    exit 1
fi
if versions=$(qvm sudo "$machine" /tmp/keygate-t4-info 2>&1); then
    printf '%s\n' "$versions"
else
    printf '%s\n' "$versions" >&2
    cat "$scratch/wire" >&2
    echo "FAIL T4: library could not query the attached key" >&2
    exit 1
fi
cat "$scratch/wire"
if ! grep -Fxq 'Version FIDO_2_0' <<< "$versions" ||
   ! grep -Eq '^To key ffffffff860008[0-9a-f]{114}$' "$scratch/wire" ||
   ! grep -Eq '^From key ffffffff860011[0-9a-f]{114}$' "$scratch/wire" ||
   [[ $(grep -Ec '^To key [0-9a-f]{8}90000104[0-9a-f]{112}$' "$scratch/wire") -ne 2 ]] ||
   [[ $(grep -Ec '^From key [0-9a-f]{8}90[0-9a-f]{4}00[0-9a-f]*4649444f5f325f30[0-9a-f]*$' "$scratch/wire") -ne 2 ]]; then
    echo "FAIL T4: expected INIT and two GetInfo exchanges with FIDO_2_0" >&2
    exit 1
fi
echo "PASS T4: library read FIDO_2_0 from the attached key"
