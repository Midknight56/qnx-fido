#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
cd "$(dirname "$0")/../.."
machine=${1:?usage: t7.sh MACHINE [baseline]}
mode=${2:-run}
if [[ $mode != run && $mode != baseline ]]; then
    echo "usage: t7.sh MACHINE [baseline]" >&2
    exit 2
fi
if [[ -z ${QNX_TARGET:-} ]]; then
    source "$HOME/qnx800/qnxsdp-env.sh"
fi
set -u
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT

target=(qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -Iinclude -Isrc/fido-hid/core)
"${target[@]}" tests/target/t7_client.c -o "$scratch/t7-client"
"${target[@]}" src/libfido2-qnx/t4_presence.c -o "$scratch/presence"
"${target[@]}" -fPIC -shared src/devh-link/link_module.c -o "$scratch/devh-link-t7.so"
"${target[@]}" src/fido-hid/qnx/fido_hid.c src/fido-hid/core/ctaphid.c -lhiddi -o "$scratch/fido-hid-t7"
gcc -std=gnu11 -Wall -Wextra -Werror -Iinclude host/hidlinkd/main.c -o "$scratch/hidlinkd"
bash src/keygate/build.sh "$scratch/keygate" "${LIBRARY_PREFIX:-$HOME/.cache/keygate/7-E/install}"
python3 -Bu tests/target/t7_run.py "$machine" "$scratch" "$mode"
