#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eu
cd "$(dirname "$0")/../.."

lab=codelab/log-in-to-a-qnx-device-with-a-security-key/log-in-to-a-qnx-device-with-a-security-key.md
fail() { echo "FAIL 7 I: $*" >&2; exit 1; }
read_doc() { sed 's/\r$//' "$1"; }

expected=$(printf '%s\n' 'Technological Implementation' 'Design' 'Potential Impact' 'Innovation & AI Creativity')
criteria=$(awk '
    /^## Judging criteria at a glance$/ { in_block = 1; next }
    /^## / && in_block { in_block = 0 }
    in_block && /^\*\*/ { text = $0; sub(/^\*\*/, "", text); sub(/\.\*\*.*/, "", text); print text }
' < <(read_doc README.md))
[[ $criteria == "$expected" ]] || fail 'README criteria names or order'
[[ $(read_doc README.md | grep -m1 '^## ') == '## Judging criteria at a glance' ]] || fail 'README must open with the criteria'
for section in 'In short' 'Try it' 'Check it' 'Limits'; do
    read_doc README.md | grep -Fxq "## $section" || fail "missing README section $section"
done
while IFS= read -r paragraph; do
    [[ $paragraph == *']('* ]] || fail "criterion has no proof link: $paragraph"
done < <(read_doc README.md | sed -n '/^## Judging criteria at a glance$/,/^## In short$/p' | grep '^\*\*')
for doc in README.md BUILD.md DESIGN.md "$lab"; do
    test -e "$doc" || fail "missing $doc"
    while IFS= read -r target; do
        target=${target#\](}
        target=${target%)}
        case $target in http://*|https://*|'#'*) continue;; esac
        test -e "$(dirname "$doc")/${target%%#*}" || fail "broken link in $doc: $target"
    done < <(grep -oE '\]\([^)]*\)' "$doc" || true)
done
awk '
    /^## / {
        if (step && !duration) exit 1
        step = 1; duration = 0
    }
    step && /^Duration: [0-9]+:[0-5][0-9](:[0-5][0-9])?$/ { duration = 1 }
    END { if (!step || !duration) exit 1 }
' < <(read_doc "$lab") || fail 'every codelab step needs a Duration line'
test -e evidence/7-I/judge-path.sh || fail 'missing judge path script'
echo 'PASS 7 I: criteria, proof links, judge path and codelab durations'
