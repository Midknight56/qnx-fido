#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -euo pipefail
repo=$(cd "$(dirname "$0")/.." && pwd -P)
dest=$(realpath -m "${1:-$HOME/.cache/keygate/upstream}")
outside_repo() {
    case "$(realpath -m "$1")/" in "$repo/"*) echo "Use a folder outside the worktree" >&2; exit 2;; esac
}
outside_repo "$dest"
mkdir -p "$dest"
fetch() {
    local name=$1 url=$2 tag=$3 revision=$4 tree="$dest/$1"
    outside_repo "$tree"
    if [[ ! -e $tree ]]; then
        git -c advice.detachedHead=false clone --quiet --depth 1 --branch "$tag" "$url" "$tree"
    fi
    if [[ $(git -C "$tree" rev-parse --show-toplevel) != "$(realpath "$tree")" ||
          $(git -C "$tree" rev-parse HEAD) != "$revision" ||
          $(git -C "$tree" rev-parse "refs/tags/$tag^{commit}") != "$revision" ||
          -n $(git -C "$tree" status --porcelain) ]]; then
        echo "Expected a clean $name $tag checkout in $tree" >&2
        exit 1
    fi
    printf '%s %s %s\n' "$name" "$tag" "$revision"
}
fetch libcbor https://github.com/PJK/libcbor.git v0.15.0 cf5bd4bd293ce730b9455fa9cd822166c3dc4599
fetch libfido2 https://github.com/Yubico/libfido2.git 1.17.0 b974e7cf2ee7392134cc12c08b76a068cf250dd8
