#!/bin/sh
set -eu
probe=${1:?pass the probe path}
policy=${2:?pass the compiled policy path}
mode=${3:-clock}

check() {
    label=$1
    expected_status=$2
    expected_output=$3
    shift 3
    status=0
    output=$("$@" 2>&1) || status=$?
    printf '%s: %s\n' "$label" "$output"
    if [ "$status" -ne "$expected_status" ] || [ "$output" != "$expected_output" ]; then
        printf 'FAIL %s: expected exit %s and "%s", got exit %s\n' \
            "$label" "$expected_status" "$expected_output" "$status" >&2
        return 1
    fi
}

case "$mode" in
    clock)
        failures=0
        check svc_locked 1 'keep: clock_settime refused (EPERM)' \
            on -S "$policy" -T svc_locked "$probe" keep || failures=1
        check svc_unlocked 0 'keep: clock_settime accepted' \
            on -S "$policy" -T svc_unlocked "$probe" keep || failures=1
        [ "$failures" -eq 0 ]
        printf '%s\n' 'PASS C5b clock policy'
        ;;
    transition)
        check transition 1 'svc_locked to svc_unlocked: secpol_transition_type refused (EPERM), still svc_locked' \
            on -S "$policy" -T svc_locked "$probe" "$policy"
        printf '%s\n' 'PASS C5b transition guard'
        ;;
    *)
        printf 'Unknown test: %s\n' "$mode" >&2
        exit 2
        ;;
esac
