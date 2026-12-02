#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -euo pipefail
img=${1:?usage: run-qemu.sh QUICK_START_OUTPUT [extra arguments]}
shift
exec "${QEMU:-qemu-system-x86_64}" -smp 2 -m 2G -enable-kvm -cpu host -snapshot \
    -drive "file=$img/disk-qemu,if=ide,format=raw" \
    -netdev "user,id=net0,hostfwd=tcp:127.0.0.1:${SSH_PORT:-2222}-:22" \
    -device virtio-net-pci,netdev=net0 -kernel "$img/ifs.bin" -serial mon:stdio \
    -chardev "socket,id=link,host=127.0.0.1,port=${LINK_PORT:-2225},server=on,wait=off" \
    -serial chardev:link -vga none -device virtio-vga -display none \
    -object rng-random,filename=/dev/urandom,id=rng0 -device virtio-rng-pci,rng=rng0 "$@"
