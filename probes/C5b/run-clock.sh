#!/bin/bash
set -eo pipefail
guest=${1:?pass the guest name}
policy=${2:?pass the policy source path}
policy_id=${3:?pass the decimal policy ID}
scratch=$(mktemp -d)
trap 'rm -f -- "$scratch/c5b-clock" "$scratch/c5b-policy.bin"; rmdir -- "$scratch"' EXIT
source ~/qnx800/qnxsdp-env.sh

qcc -Vgcc_ntox86_64 -Wall -Wextra -Werror -o "$scratch/c5b-clock" probes/C5/clock.c
secpolcompile -m -p "$policy_id" -o "$scratch/c5b-policy.bin" "$policy"
qvm put "$guest" "$scratch/c5b-clock" "$scratch/c5b-policy.bin" probes/C5b/test-policy.sh /tmp
qvm sudo "$guest" secpol -Q
qvm sudo "$guest" secpolpush /tmp/c5b-policy.bin
qvm sudo "$guest" secpol -Q
qvm sudo "$guest" sh /tmp/test-policy.sh /tmp/c5b-clock /tmp/c5b-policy.bin
