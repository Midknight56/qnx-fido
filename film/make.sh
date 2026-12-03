#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
set -eo pipefail
cd -- "$(dirname -- "$0")/.."
export PYTHONDONTWRITEBYTECODE=1

mode=${1:-capture}
for program in ffmpeg ffprobe tesseract; do command -v "$program" >/dev/null; done
if [[ $mode == check ]]; then
    python3 -m unittest discover -s film -p test_check.py
    python3 film/check.py evidence/film
    exit
fi
if [[ $mode != capture ]]; then
    echo 'Usage: bash film/make.sh [capture|check]' >&2
    exit 2
fi

command -v asciinema >/dev/null
command -v script >/dev/null
python3 -c 'import PIL, pyte'
export KEYGATE_BROWSER="${KEYGATE_BROWSER:-$HOME/.cache/qnx-browser/chrome-headless-shell-linux64/chrome-headless-shell}"
test -x "$KEYGATE_BROWSER"
work=$(mktemp -d -t keygate-live.XXXXXX)
trap 'rm -rf -- "$work"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
source ~/qnx800/qnxsdp-env.sh
mkdir "$work/source" "$work/media"
tar --exclude=__pycache__ -cf - include src scripts tests tools host patches policy |
    tar -xf - -C "$work/source"
(
    cd "$work/source"
    bash scripts/build.sh
    bash src/libfido2-qnx/build.sh "$work/library"
    bash src/session/build.sh "$work"
    bash src/keygate/build.sh "$work/keygate" "$work/library/install"
    qcc -Vgcc_ntox86_64 -Iinclude src/libfido2-qnx/t4_presence.c -o "$work/presence"
) >"$work/build.txt" 2>&1 || {
    tail -25 "$work/build.txt" >&2
    exit 1
}
python3 -u film/capture.py "$work" "${2:-qnx-fido-g1-1}"
python3 -u film/render.py "$work"
mkdir -p evidence/film
cp -a "$work/media/." evidence/film/
(
    python3 -m unittest discover -s film -p test_check.py
    python3 film/check.py evidence/film
) 2>&1 | tee evidence/film/check-after.txt
