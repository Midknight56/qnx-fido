#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
set -euo pipefail
cd "$(dirname "$0")/../.."

run_guest() {
    local state boot attempt
    for ((attempt = 0; attempt <= 15; attempt++)); do
        state=$(tools/qvm list)
        if awk -v name="$machine" '$1 == name && $2 == "active" { found = 1 }
            END { exit !found }' <<< "$state"; then
            echo "FAIL T8: $machine is already active" >&2
            return 1
        fi
        trap 'tools/qvm down "$machine"' EXIT
        trap 'exit 130' INT
        trap 'exit 143' TERM
        if boot=$(tools/qvm up "$machine" --serial-link 2>&1); then
            bash src/session/t6.sh "$machine" "${LIBRARY_PREFIX:-}" touch-to-session
            return
        fi
        if [[ $boot == *"$machine is already up"* ]]; then
            trap - EXIT
        fi
        if [[ $boot != *"limit reached:"* ]]; then
            echo "FAIL T8: could not start $machine" >&2
            awk '/^qvm:/ && !/stopped while booting|did not answer ssh/' <<< "$boot" >&2
            return 1
        fi
        trap - EXIT
        echo "$boot" >&2
        if ((attempt < 15)); then
            sleep 120
        fi
    done
    return 1
}

if [[ ${1:-} =~ ^qnx-fido-g2-[1-9][0-9]*$ && $# == 1 ]]; then
    mkdir -p evidence/7-L
    (machine=$1; run_guest) | tee evidence/7-L/t8-touch-to-session.txt
    exit
fi

python3 -B - "$@" <<'PY'
import os
from pathlib import Path
import re
from statistics import median
import subprocess
import sys
from tempfile import TemporaryDirectory
from time import monotonic_ns

sys.path.insert(0, "host/hidlinkd")
from softkey import CommandError, Credential, SoftKey


RUNS = 20
READY = re.compile(rb"SESSION ready ([1-9][0-9]*) ([1-9][0-9]*)\n")
LAUNCH = ("printf \"quit\\n\" | on -S /opt/keygate/etc/service.policy.bin "
          "-T svc_launcher /opt/keygate/bin/session-launcher open 8")


def active_guests(listing):
    return sum(row.split()[1:2] == ["active"] for row in listing.splitlines())


def collect(args, touch_log, run):
    times = []
    other_lines = []
    with subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.STDOUT) as process:
        for line in process.stdout:
            received = monotonic_ns()
            match = READY.fullmatch(line)
            if match and match[1] != match[2]:
                times.append(received)
            else:
                other_lines.append(line)
        if process.wait() != 0 or len(times) != 1 or other_lines:
            detail = b"".join(other_lines).decode(errors="replace").strip()
            raise ValueError(f"run {run}: expected one ready line and a clean exit"
                             f" (exit {process.returncode}, ready lines {len(times)}) {detail}")
    touches = touch_log.read_text(encoding="ascii").splitlines() if touch_log.exists() else []
    if len(touches) != run:
        raise ValueError(f"run {run}: expected {run} touch records, found {len(touches)}")
    touched = int(touches[-1])
    if not 0 < touched <= times[0]:
        raise ValueError(f"run {run}: touch timestamp must come before readiness")
    return touched, times[0]


def report_summary(samples):
    seconds = [duration / 1_000_000_000 for duration in samples]
    print(f"{len(seconds)} runs. Median {median(seconds):.6f} s, "
          f"slowest {max(seconds):.6f} s, fastest {min(seconds):.6f} s.", flush=True)


def measure(machine, touch_log):
    os.environ["QVM_TIMEOUT"] = "30"
    samples = []
    print("Software key touch to service session. Time includes the host bridge "
          "and the guest network hop.", flush=True)
    for run in range(1, RUNS + 1):
        listing = subprocess.check_output(["tools/qvm", "list"], text=True, timeout=10)
        touched, ready = collect(["tools/qvm", "sudo", machine, LAUNCH], touch_log, run)
        duration = ready - touched
        samples.append(duration)
        print(f"Run {run:02}: {duration / 1_000_000_000:.6f} s, active guests "
              f"{active_guests(listing)}, touch {touched} ns, ready {ready} ns.", flush=True)
    report_summary(samples)


def check_samples(key, request, touch_log):
    ready_line = [sys.executable, "-c", "print('SESSION ready 123 456', flush=True)"]
    samples = []
    for run in range(1, RUNS + 1):
        before_touch = monotonic_ns()
        reply = key.get_assertion(request)
        after_touch = monotonic_ns()
        touched, ready = collect(ready_line, touch_log, run)
        assert before_touch <= touched <= after_touch <= ready
        assert reply[2][32] == 1, "reply omitted touch flag"
        samples.append(ready - touched)
    assert len(samples) == 20
    assert active_guests("NAME STATE SSH\none active 20\ntwo inactive 21\nthree active 22") == 2
    for command, run, expected in (
        (ready_line, RUNS + 1, "expected 21 touch records"),
        (ready_line, RUNS - 1, "expected 19 touch records"),
        ([sys.executable, "-c", "print('SESSION ready 123 456\\nSESSION ready 123 456')"],
         RUNS, "ready lines 2"),
        ([sys.executable, "-c", "print('SESSION ready 123 456', end='')"], RUNS, "ready lines 0"),
        ([*ready_line[:2], ready_line[2] + "; raise SystemExit(1)"], RUNS, "exit 1"),
    ):
        try:
            collect(command, touch_log, run)
        except ValueError as error:
            assert expected in str(error)
        else:
            raise AssertionError(f"bad sample accepted: {expected}")
    print("PASS T8 dry run: 20 synthetic ready lines, touch checks, bad samples, active guest count")


def dry_run():
    with TemporaryDirectory() as scratch:
        touch_file = Path(scratch) / "permit"
        touch_log = Path(scratch) / "touches"
        key = SoftKey(touch_file, touch_log=touch_log)
        touch_file.touch()
        rp = "t8.test"
        client_hash = bytes(32)
        credential_id = b"test credential"
        key.credentials[credential_id] = Credential(rp)
        key.make_credential({1: client_hash, 2: {"id": rp}, 3: {"id": b"user"},
                             4: [{"type": "public-key", "alg": -7}]})
        assert not touch_log.exists(), "enrollment recorded a touch"
        request = {1: rp, 2: client_hash, 3: [{"type": "public-key", "id": credential_id}]}
        touch_file.unlink()
        try:
            key.get_assertion(request)
        except CommandError as error:
            assert error.args == (0x27,)
        else:
            raise AssertionError("missing touch was accepted")
        key.get_assertion({**request, 5: {"up": False}})
        assert not touch_log.exists(), "an assertion without touch recorded a touch"
        touch_file.touch()
        check_samples(key, request, touch_log)


try:
    if sys.argv[1:] == ["--dry-run"]:
        dry_run()
    elif len(sys.argv) == 4 and sys.argv[1] == "--measure":
        measure(sys.argv[2], Path(sys.argv[3]))
    else:
        sys.exit("usage: t8_touch_to_session.sh qnx-fido-g2-N | --dry-run")
except (OSError, ValueError, subprocess.SubprocessError) as error:
    sys.exit(f"FAIL T8: {error}")
PY
