#!/bin/sh
set -eu
printf 'uid='
id -u
printf '%s\n' 'pidin security types (first twelve lines):'
pidin -f a_n | head -n 12
printf '%s\n' 'pidin policy process matches:'
arguments=$(pidin arguments)
printf '%s\n' "$arguments" | grep -i secpol || printf '%s\n' '(none)'
printf '%s\n' 'pidin process manager options:'
pidin -p 1 arguments
printf '%s\n' 'Policy entries in /proc/boot:'
ls /proc/boot | grep -i secpol || printf '%s\n' '(none)'
printf '%s\n' 'Shell scripts in /proc/boot:'
for script in /proc/boot/*.sh; do
    [ -f "$script" ] || continue
    printf '%s\n' "$script"
    grep -in secpol "$script" || :
done
if command -v secpol >/dev/null; then
    printf '%s\n' 'secpol -Q:'
    secpol -Q
fi
if command -v secpolpush >/dev/null; then
    printf '%s\n' 'secpolpush path:'
    command -v secpolpush
fi
