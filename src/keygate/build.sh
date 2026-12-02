#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
package=$(cd "$(dirname "$0")" && pwd -P)
repo=$(cd "$package/../.." && pwd -P)
output=$(realpath -m "${1:?usage: build.sh OUTPUT [LIBRARY_PREFIX]}")
prefix=${2:-$HOME/.cache/keygate/7-E/install}
if [[ $output == "$repo" || $output == "$repo/"* ]]; then
    echo "Use an output path outside the checkout." >&2
    exit 2
fi
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u

sdk_lib="$QNX_TARGET/x86_64/usr/lib"
qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror \
    -I "$repo/include" -I "$prefix/include" "$package/keygate.c" "$package/credential.c" \
    "$prefix/lib/libfido2.a" "$prefix/lib/libcbor.a" "$sdk_lib/libcrypto.so.3" "$sdk_lib/libz.a" \
    -o "$output"
