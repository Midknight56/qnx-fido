#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
package=$(cd "$(dirname "$0")" && pwd -P)
repo=$(cd "$package/../.." && pwd -P)
output=$(realpath -m "${1:?usage: build.sh OUTPUT_DIRECTORY}")
ancestor=$output
while [[ $ancestor != / ]]; do
    if [[ -e $ancestor/.git ]]; then
        echo 'Use an output directory outside the checkout.' >&2
        exit 2
    fi
    ancestor=$(dirname "$ancestor")
done
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u

mkdir -p "$output"
policy_id=1767
secpolcompile -m -p "$policy_id" -o "$output/service.policy.bin" "$repo/policy/service.policy"
target=(qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror)
"${target[@]}" -DSESSION_POLICY_ID="$policy_id" "$package/launcher.c" "$repo/src/audit/audit.c" \
    -lsecpol -o "$output/session-launcher"
"${target[@]}" "$package/service_clock.c" -o "$output/service-clock"
