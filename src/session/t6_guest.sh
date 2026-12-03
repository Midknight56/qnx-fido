#!/bin/sh
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
set -eu

guest=/tmp/keygate-t6
install=/opt/keygate
policy=$install/etc/service.policy.bin
launcher=$install/bin/session-launcher
audit=$install/var/audit.tsv
session=

cleanup() {
    if [ -n "$session" ]; then
        kill -TERM "$session" 2>/dev/null || true
        wait "$session" 2>/dev/null || true
    fi
}
trap cleanup EXIT

fail() {
    echo "FAIL T6: $*" >&2
    if [ -f "$guest/session.out" ]; then
        cat "$guest/session.out" >&2
    fi
    exit 1
}

expect() {
    expected_status=$1
    expected_output=$2
    shift 2
    status=0
    output=$("$@" 2>&1) || status=$?
    [ "$status" -eq "$expected_status" ] && [ "$output" = "$expected_output" ] ||
        fail "wanted exit $expected_status and $expected_output, got $status and $output"
}

launch() {
    on -S "$policy" -T svc_launcher "$launcher" "$@"
}

await_line() {
    pattern=$1
    limit=$2
    count=0
    until grep -Eq "$pattern" "$guest/session.out"; do
        kill -0 "$session" 2>/dev/null || fail "session ended while waiting for $pattern"
        [ "$count" -lt "$limit" ] || fail "missing $pattern"
        sleep 0.1
        count=$((count + 1))
    done
}

enroll() {
    cp "$guest/keygate" "$install/bin/keygate.next"
    chmod 0700 "$install/bin/keygate.next"
    mv -f "$install/bin/keygate.next" "$install/bin/keygate"
    "$install/bin/keygate" enroll
}

if [ "${1:-}" = enroll ]; then
    enroll
    exit
fi

expect 2 'Launcher type required' "$launcher" locked
expect 1 'CLOCK refused locked' launch locked
expect 1 'svc_locked to svc_unlocked: secpol_transition_type refused (EPERM), still svc_locked' \
    on -S "$policy" -T svc_locked "$guest/transition" "$policy"
echo 'PASS T6: locked clock refused and locked type could not select unlocked'

cp "$guest/t6_verifier" "$install/bin/keygate"
chmod 0700 "$install/bin/keygate"
for mode in empty extra uppercase truncated unterminated nul failed; do
    printf '%s\n' "$mode" > "$guest/verifier-case"
    expect 1 'SESSION refused verification' launch open 8
done
echo 'PASS T6: seven bad verifier handoffs refused'

enroll

mkfifo -m 0600 "$guest/commands"
launch open 8 < "$guest/commands" > "$guest/session.out" 2>&1 &
session=$!
exec 3> "$guest/commands"
await_line '^SESSION ready [1-9][0-9]* [1-9][0-9]*$' 150
set -- $(sed -n 's/^SESSION ready //p' "$guest/session.out")
[ "$#" -eq 2 ] && [ "$1" != "$2" ] || fail 'expected distinct tool and child'
tool=$1
worker=$2
kill -0 "$tool" "$worker" || fail 'tool and child must both be live'
printf 'clock\n' >&3
await_line '^CLOCK allowed$' 40
echo 'PASS T6: live tool and child, clock allowed with verified key'

# An incomplete command must not keep a session open past its deadline.
printf 'clo' >&3
await_line '^SESSION expired$' 120
count=0
while kill -0 "$tool" 2>/dev/null || kill -0 "$worker" 2>/dev/null; do
    [ "$count" -lt 20 ] || fail 'service tool or child survived expiry'
    sleep 0.1
    count=$((count + 1))
done
printf 'ck\n' >&3
await_line '^CLOCK refused expired$' 40
printf 'quit\n' >&3
exec 3>&-
wait "$session" || fail 'session did not close cleanly'
session=
echo 'PASS T6: expiry removed tool and child, next clock request refused'

expect 1 'CLOCK refused locked' launch locked
[ -f "$audit" ] || fail 'audit log missing'
[ "$(ls -ln "$audit" | awk '{print $1, $3}')" = '-rw------- 0' ] || fail 'audit log permissions'
echo 'PASS T6: fresh locked clock refused and audit log is private'
