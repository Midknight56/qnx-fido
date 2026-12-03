#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
# Runs the entry gate three times on the current commit and saves one table with the commit hash.
# Usage: bash scripts/gate3.sh   (from the project folder; the tree must have no uncommitted changes)
set -u
cd "$(dirname "$0")/.." || exit 1
PATH="$PWD/tools:$PATH"; export PATH
commit=$(git rev-parse --short HEAD) || exit 1
if [[ -n $(git -c core.autocrlf=true status --porcelain --untracked-files=no) ]]; then
    echo "Commit your changes first: the table must name the code that ran." >&2; exit 1
fi
day=$(date -u +%Y-%m-%d)
out=evidence/gate/gate-3-runs-$day.md
mkdir -p evidence/gate
rows=()
for n in 1 2 3; do
    guests=$(qvm list 2>/dev/null | awk '$2 == "active"' | wc -l)
    start=$(date -u +%H:%M:%SZ)
    table=evidence/gate/gate-$day-$commit-run$n.md
    bash scripts/gate.sh qnx-fido-g4-$n > "$table" 2> "evidence/gate/gate-$day-$commit-run$n.log"
    rc=$?
    pass=$(grep -c '| PASS |' "$table"); total=$(grep -c -E '\| (PASS|FAIL|RED) \|' "$table")
    rows+=("| $n | $commit | $start | $guests | $pass of $total | $([[ $rc == 0 ]] && echo PASS || echo FAIL) | [table]($(basename "$table")) |")
done
{
    echo "# Gate, three runs on commit $commit ($day)"
    echo
    echo "Each run starts its own fresh machines. Active guests is the number of other QNX guests running on the PC when the run began."
    echo
    echo "| Run | Commit | Start (UTC) | Active guests | Rows passed | Result | Full table |"
    echo "| --- | --- | --- | --- | --- | --- | --- |"
    printf '%s\n' "${rows[@]}"
} > "$out"
cat "$out"
! grep -q '| FAIL |' "$out"
