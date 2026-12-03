# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""T9: how late a service session ends after its deadline, measured by Keygate's own launcher."""

import re
from statistics import median
import subprocess
import sys

# The limit is written before any run. Do not change it after a run.
RUNS = 20
SESSION_SECONDS = 2
LIMIT_US = 100_000
REQUIREMENT = (f"Requirement: all {RUNS} sessions end, and in every run the service tool is gone "
               f"within {LIMIT_US // 1000} ms of the deadline (worst case, not a percentile).")

READY = re.compile(r"SESSION ready [1-9][0-9]* [1-9][0-9]*")
EXPIRY = re.compile(r"SESSION expiry woke_us=(-?[0-9]+) gone_us=(-?[0-9]+)")
LAUNCH = (f"(sleep {SESSION_SECONDS + 4}; printf \"quit\\n\") | on -S /opt/keygate/etc/service.policy.bin "
          f"-T svc_launcher /opt/keygate/bin/session-launcher open {SESSION_SECONDS}")


def active_guests():
    """Count the active guests on the PC, or return "unknown" if the list is slow. Not part of the timing."""
    try:
        listing = subprocess.check_output(["tools/qvm", "list"], text=True, timeout=60)
    except (OSError, subprocess.SubprocessError):
        return "unknown"
    return sum(row.split()[1:2] == ["active"] for row in listing.splitlines())


def parse(lines, run):
    """Return (woke_us, gone_us) from one session's output, or raise ValueError."""
    lines = [line.strip() for line in lines if line.strip()]
    if len(lines) != 3 or not READY.fullmatch(lines[0]) or lines[1] != "SESSION expired":
        raise ValueError(f"run {run}: expected ready, expired and expiry lines, got {lines}")
    match = EXPIRY.fullmatch(lines[2])
    if not match:
        raise ValueError(f"run {run}: no expiry timing line, got {lines[2]}")
    woke, gone = int(match[1]), int(match[2])
    if not 0 <= woke <= gone:
        raise ValueError(f"run {run}: times must not come before the deadline ({woke}, {gone})")
    return woke, gone


def commit():
    """The commit that first wrote the limit line, so later harness edits do not hide it."""
    out = subprocess.run(["git", "log", "--reverse", "--format=%h", "-S", f"LIMIT_US = {LIMIT_US:_}",
                          "--", "tests/target/t9_expiry.py"], capture_output=True, text=True)
    return (out.stdout.split() or ["unknown"])[0]


def summary(samples):
    ended = len(samples)
    gone = [g for _, g in samples]
    woke = [w for w, _ in samples]
    inside = sum(g <= LIMIT_US for g in gone)
    print(f"{ended} of {RUNS} sessions ended. {inside} of {ended} had the tool gone within "
          f"{LIMIT_US // 1000} ms of the deadline.", flush=True)
    print(f"Deadline to tool gone: median {median(gone) / 1000:.3f} ms, worst {max(gone) / 1000:.3f} ms, "
          f"best {min(gone) / 1000:.3f} ms.", flush=True)
    print(f"Deadline to launcher wake up: median {median(woke) / 1000:.3f} ms, "
          f"worst {max(woke) / 1000:.3f} ms.", flush=True)
    return ended == RUNS and inside == ended


def measure(machine):
    print(REQUIREMENT, flush=True)
    print(f"Limit set in commit {commit()}.", flush=True)
    print("Measured by Keygate's own session launcher on a QEMU guest: monotonic clock from the deadline to "
          "the launcher waking, and to the service tool group being killed and reaped.", flush=True)
    samples = []
    for run in range(1, RUNS + 1):
        guests = active_guests()
        out = subprocess.run(["tools/qvm", "sudo", machine, LAUNCH], capture_output=True, text=True,
                             timeout=120)
        if out.returncode != 0:
            raise ValueError(f"run {run}: launcher exit {out.returncode} {out.stdout} {out.stderr}")
        woke, gone = parse(out.stdout.splitlines(), run)
        samples.append((woke, gone))
        print(f"Run {run:02}: tool gone {gone / 1000:.3f} ms after the deadline, launcher woke "
              f"{woke / 1000:.3f} ms after it, active guests {guests}.", flush=True)
    if summary(samples):
        print("PASS T9: every session ended inside the limit", flush=True)
    else:
        sys.exit("FAIL T9: a session ended late or did not end")


def dry_run():
    good = ["SESSION ready 10 11", "SESSION expired", "SESSION expiry woke_us=900 gone_us=2400"]
    assert parse(good, 1) == (900, 2400)
    for bad in (good[:2], [good[0], "SESSION expired", "SESSION expiry woke_us=-5 gone_us=10"],
                [good[0], "SESSION expired", "SESSION expiry woke_us=50 gone_us=10"],
                ["SESSION ready 1 2", "CLOCK allowed", good[2]]):
        try:
            parse(bad, 1)
        except ValueError:
            continue
        raise AssertionError(f"bad sample accepted: {bad}")
    assert summary([(900, 2400)] * RUNS)
    assert not summary([(900, 2400)] * (RUNS - 1) + [(900, LIMIT_US + 1)])
    assert not summary([(900, 2400)] * (RUNS - 1))
    print("PASS T9 dry run: parser, ordering checks and the limit")


if __name__ == "__main__":
    try:
        if sys.argv[1:] == ["--dry-run"]:
            dry_run()
        elif len(sys.argv) == 3 and sys.argv[1] == "--measure":
            measure(sys.argv[2])
        else:
            sys.exit("usage: t9_expiry.py --measure MACHINE | --dry-run")
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        sys.exit(f"FAIL T9: {error}")
