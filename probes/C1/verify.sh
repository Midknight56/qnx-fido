#!/usr/bin/env bash
set -euo pipefail

if (( $# < 2 || $# > 3 )); then
    echo "Usage: bash $0 GUEST OUTPUT_PREFIX [SERVER_PATH]" >&2
    exit 2
fi

guest=$1
prefix=$2
shift 2

capture_writes() {
    qvm sudo "$guest" slog2info | sed -n 's/.*fido_c1: \(Output .*\)/\1/p'
}

capture_writes > "$prefix.before.txt"
client_rc=0
qvm sudo "$guest" /tmp/hidlist "$@" > "$prefix.client.txt" 2>&1 || client_rc=$?
cat "$prefix.client.txt"
capture_writes > "$prefix.after.txt"

prior=$(wc -l < "$prefix.before.txt")
if ! cmp -s "$prefix.before.txt" <(head -n "$prior" "$prefix.after.txt"); then
    echo "FAIL C2: previous output log lines changed during the run" >&2
    exit 1
fi
tail -n "+$((prior + 1))" "$prefix.after.txt" > "$prefix.module.txt"
cat "$prefix.module.txt"
python3 "$(dirname "$0")/check.py" "$prefix.client.txt" "$prefix.module.txt" | tee "$prefix.check.txt"
exit "$client_rc"
