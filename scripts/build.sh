#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
cd "$(dirname "$0")/.."
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u
mkdir -p build/{host,x86_64}
flags=(-std=gnu11 -Wall -Wextra -Werror -Iinclude -Isrc/fido-hid/core)
gcc "${flags[@]}" host/hidlinkd/main.c -o build/host/hidlinkd
target=(qcc -Vgcc_ntox86_64 "${flags[@]}")
"${target[@]}" -fPIC -shared src/devh-link/link_module.c -o build/x86_64/devh-link.so
"${target[@]}" src/fido-hid/qnx/fido_hid.c src/fido-hid/core/ctaphid.c -lhiddi -o build/x86_64/fido-hid
"${target[@]}" tests/target/skeleton_client.c -lhiddi -o build/x86_64/skeleton_client
"${target[@]}" tests/host/test_contracts.c -o build/x86_64/test_contracts
make -C tests/host test
