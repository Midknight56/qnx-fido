# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Run the T7 cases against an isolated test key."""

import os
from pathlib import Path
import queue
import re
import signal
import subprocess
import sys
import threading
import time
os.environ["PATH"] = str(Path(__file__).resolve().parents[2] / "tools") + os.pathsep + os.environ.get("PATH", "")  # PATH_TOOLS: repo copy of qvm first


GUEST = "/tmp/keygate-t7"
STORE = f"{GUEST}/store"
MODULE = "devh-link-t7.so"
DRIVER = "fido-hid-t7"
PROGRAMS = (MODULE, DRIVER, "keygate", "presence", "t7-client")
ROOT = Path(__file__).resolve().parents[2]


def require(ok, message):
    if not ok:
        raise RuntimeError(message)


def command(args, deadline=15, check=True):
    return subprocess.run(args, capture_output=True, text=True, timeout=deadline, check=check)


def stop(process):
    if process is None:
        return
    try:
        os.killpg(process.pid, signal.SIGTERM)
    except ProcessLookupError:
        pass
    try:
        process.wait(timeout=5)
    except subprocess.TimeoutExpired:
        os.killpg(process.pid, signal.SIGKILL)
        process.wait(timeout=5)


class TestRun:
    def __init__(self, machine, scratch, baseline):
        self.machine = machine
        self.scratch = scratch
        self.baseline = baseline
        self.root = ["qvm", "sudo", machine]
        self.bridge = self.client = None
        self.created = self.mounted = self.started = False
        self.bridge_logs = []
        self.verifier_calls = self.verifier_replies = self.refusals = 0

    def setup(self):
        details = command(["qvm", "info", self.machine]).stdout
        match = re.search(r"^serial_link_tcp=(\d+) ", details, re.MULTILINE)
        require(match, "test guest needs a serial link port")
        self.port = match[1]
        command(["qvm", "ssh", self.machine, "mkdir", "-m", "0700", GUEST])
        self.created = True
        command(["qvm", "put", self.machine, *(self.scratch / name for name in PROGRAMS), GUEST])
        command(self.root + [f"chown 0 {GUEST} {GUEST}/* && mkdir -m 0700 {STORE}"])
        command(self.root + [f"on -d {GUEST}/{DRIVER} </dev/null >{GUEST}/driver.log 2>&1"])
        self.started = True
        command(self.root + ["on", "-W", "8", "-w", "/dev/fido/0"])
        command(self.root + ["mount", "-T", "io-hid", f"{GUEST}/{MODULE}"])
        self.mounted = True
        self.connect("normal")
        command(self.root + [f"{GUEST}/presence", "present"], deadline=15)

    def connect(self, mode):
        self.set_mode(mode)
        if self.baseline:
            key = [ROOT / "host/hidlinkd/softkey.py"]
        else:
            key = [ROOT / "tests/target/t7_key.py", "--touch-file", self.scratch / "mode"]
        log = self.scratch / f"bridge{len(self.bridge_logs)}"
        self.bridge_logs.append(log)
        with log.open("w") as output:
            self.bridge = subprocess.Popen(
                [self.scratch / "hidlinkd", self.port, "--softkey", *key],
                stdout=output, stderr=subprocess.STDOUT, start_new_session=True,
            )

    def set_mode(self, mode):
        temporary = self.scratch / "mode.next"
        temporary.write_text(mode)
        temporary.replace(self.scratch / "mode")

    def verifier(self, action):
        self.verifier_calls += 1
        result = command(self.root + [f"{GUEST}/keygate", action, STORE], deadline=40, check=False)
        self.verifier_replies += 1
        return result

    def assertion_cases(self):
        enrolled = self.verifier("enroll")
        require(enrolled.returncode == 0, f"test key enrollment: {enrolled.stderr.strip()}")

        def accepted():
            result = self.verifier("verify")
            require(result.returncode == 0 and not result.stderr and
                    re.fullmatch(r"VERIFIED [0-9a-f]{64}\n", result.stdout), "valid assertion was refused")

        accepted()
        command(self.root + ["cp", f"{STORE}/credential", f"{GUEST}/credential.saved"])
        for mode, expected in (
            ("no_touch", "touch"),
            ("bad_counter", "counter"),
            ("different", "key did not answer"),
            ("wrong_signer", "signature"),
        ):
            self.set_mode(mode)
            result = self.verifier("verify")
            require(result.returncode == 1 and not result.stdout and
                    result.stderr == f"Refused: {expected}\n",
                    f"assertion fixture {mode} expected refusal {expected}, got exit {result.returncode}")
            command(self.root + ["cmp", f"{STORE}/credential", f"{GUEST}/credential.saved"])
            self.refusals += 1
            print(f"PASS T7: verifier refused {expected} and kept the saved credential")
        self.set_mode("normal")
        accepted()
        self.verifier_counts()

    def verifier_counts(self):
        print(f"T7 verifier submitted={self.verifier_calls} completed={self.verifier_replies} "
              f"expected_refusals={self.refusals} outstanding={self.verifier_calls - self.verifier_replies}")

    def check_bridge(self):
        require(self.bridge.poll() is None, "bridge or key fixture stopped early")

    def marker(self, name):
        until = time.monotonic() + 10
        while time.monotonic() < until:
            self.check_bridge()
            if (self.scratch / name).is_file():
                return
            time.sleep(0.02)
        raise RuntimeError(f"key fixture did not report {name}")

    def device_cases(self):
        self.client = subprocess.Popen(
            self.root + [f"{GUEST}/t7-client"], stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
            text=True, start_new_session=True, env={**os.environ, "QVM_TIMEOUT": "14500"},
        )
        events = queue.Queue()

        def read_events():
            with self.client.stdout as output:
                for line in output:
                    line = line.rstrip()
                    print(line)
                    events.put(line)
            events.put(None)

        def expect(want, deadline):
            until = time.monotonic() + deadline
            while True:
                try:
                    line = events.get(timeout=max(0, until - time.monotonic()))
                except queue.Empty as error:
                    raise RuntimeError(f"device client did not reach {want}") from error
                require(line is not None, f"device client ended before {want}")
                if line.startswith(want):
                    return line

        reader = threading.Thread(target=read_events, daemon=True)
        reader.start()
        expect("T7 HOLD", 35)
        self.marker("silent")
        self.marker("held")
        command(self.root + ["touch", f"{GUEST}/held-seen"], deadline=8)
        expect("T7 RELEASE", 10)
        (self.scratch / "release").touch()
        expect("T7 REMOVE", 20)
        self.marker("remove")
        stop(self.bridge)
        self.bridge = None
        expect("T7 REMOVED", 24)
        self.connect("normal")
        expect("PASS T7: a new key generation", 25)
        totals = expect("T7 device submitted=", 14410)
        require(self.client.wait(timeout=5) == 0, "device client exit")
        reader.join(timeout=5)
        self.check_bridge()
        require(totals == "T7 device submitted=100012 completed=100012 expected_refusals=4 "
                "framing_errors=0 outstanding=0 load=100000", "unexpected final device counts")
        key_counts = (self.scratch / "load-counts").read_text()
        require(key_counts == "50000 50000", "key fixture did not see every load request once")
        print("T7 key fixture client_1=50000 client_2=50000")
        print("PASS T7: 100000 load transactions, 8 expected refusals, 0 framing errors, 0 outstanding")

    def cleanup(self):
        problems = []
        for process in (self.client, self.bridge):
            try:
                stop(process)
            except (OSError, subprocess.TimeoutExpired) as error:
                problems.append(str(error))
        actions = []
        if self.started:
            actions.extend([(["slay", "-f", DRIVER], False), (["test ! -e /dev/fido/0"], True)])
        if self.mounted:
            actions.append((["umount", f"/dev/io-hid/{MODULE}"], True))
        if self.created:
            files = " ".join(f"{GUEST}/{name}" for name in (*PROGRAMS, "credential.saved", "held-seen",
                                                          "driver.log"))
            actions.append(([f"rm -f {files} {STORE}/credential {STORE}/credential.lock "
                             f"{STORE}/credential.next && "
                             f"{{ test ! -d {STORE} || rmdir {STORE}; }} && rmdir {GUEST}"], True))
        for args, check in actions:
            try:
                command(self.root + args, deadline=8, check=check)
            except (OSError, subprocess.SubprocessError) as error:
                problems.append(f"{args[0]}: {error}")
        require(not problems, "cleanup: " + ", ".join(problems))

    def run(self):
        try:
            self.setup()
            self.assertion_cases()
            self.device_cases()
        except (OSError, RuntimeError, subprocess.SubprocessError):
            self.verifier_counts()
            for log in self.bridge_logs:
                print(log.read_text(), end="", file=sys.stderr)
            raise
        finally:
            self.cleanup()


if __name__ == "__main__":
    try:
        TestRun(sys.argv[1], Path(sys.argv[2]), sys.argv[3] == "baseline").run()
    except (OSError, RuntimeError, subprocess.SubprocessError) as error:
        print(f"FAIL T7: {error}", file=sys.stderr)
        sys.exit(1)
