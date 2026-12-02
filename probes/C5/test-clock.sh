#!/bin/sh
set -eu
probe=${1:?pass the clock probe path}

check() {
    status=0
    output=$("$probe" "$1") || status=$?
    printf '%s\n' "$output"
    if [ "$status" -ne "$2" ] || [ "$output" != "$3" ]; then
        printf 'FAIL %s: expected exit %s and "%s", got exit %s\n' "$1" "$2" "$3" "$status" >&2
        exit 1
    fi
}

check keep 0 'keep: clock_settime accepted'
check drop 1 'drop: clock_settime refused (EPERM)'
printf '%s\n' 'PASS C5 clock ability'
