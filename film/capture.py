# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Record a guest terminal and capture the changing product audit page."""

import codecs
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import shlex
import signal
import subprocess
import sys
from threading import Lock, Thread
from time import monotonic, sleep

import pyte

from check import AUDIT_EVENTS, CLIPS, cast_data, require_clear


ROOT = Path(__file__).resolve().parents[1]
QVM = ROOT / "tools/qvm"
STAGE = "/tmp/keygate-film"
GUEST_SCRIPT = f"sh {STAGE}/guest.sh"
PROMPT = "root@qnx # "
SESSION_SECONDS = 20


def run(*args, timeout=30):
    return subprocess.run(args, capture_output=True, timeout=timeout, text=True)


def command(*args, timeout=30):
    result = run(*args, timeout=timeout)
    if result.returncode:
        raise RuntimeError(f"{Path(args[0]).name} returned {result.returncode}: {result.stderr.strip()}")
    return result.stdout


def wait_for(read, label, timeout=10):
    end = monotonic() + timeout
    while monotonic() < end:
        if value := read():
            return value
        sleep(0.025)
    raise RuntimeError(f"Timed out waiting for {label}")


def at(when):
    sleep(max(0, when - monotonic()))


@contextmanager
def process(args, **options):
    with subprocess.Popen(args, start_new_session=True, **options) as child:
        try:
            yield child
        finally:
            if child.poll() is None:
                os.killpg(child.pid, signal.SIGTERM)
                try:
                    child.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    os.killpg(child.pid, signal.SIGKILL)
                    child.wait()


@contextmanager
def machine(name):
    if not re.fullmatch(r"[a-z0-9][a-z0-9-]*-\d+", name):
        raise ValueError("Use a worker name followed by a machine number")
    if re.search(rf"^{re.escape(name)}\s+active\b", command(QVM, "list"), re.M):
        raise RuntimeError(f"{name} is already active")
    started = False
    try:
        for attempt in range(16):
            started = True
            result = run(QVM, "up", name, "--serial-link", timeout=200)
            if result.returncode == 0:
                break
            if "limit reached" not in result.stderr.lower():
                raise RuntimeError(f"Machine start returned {result.returncode}: {result.stderr.strip()}")
            started = False
            if attempt == 15:
                raise RuntimeError("No slot opened in 30 minutes")
            print("Waiting two minutes for a machine slot.", flush=True)
            sleep(120)
        yield
    finally:
        if started:
            command(QVM, "down", name, timeout=50)
            if re.search(rf"^{re.escape(name)}\s+active\b", command(QVM, "list"), re.M):
                raise RuntimeError(f"Capture guest {name} is still active")
            print(f"Capture guest {name} stopped.")


class Guest:
    def __init__(self, name, work):
        self.name = name
        self.work = work
        info = command(QVM, "info", name)
        self.ports = dict(re.findall(r"(\w+)=(\d+)\b", info))

    def sudo(self, program):
        return command(QVM, "sudo", self.name, program)

    def install(self):
        self.sudo(f"mkdir {STAGE} && chown qnxuser {STAGE}")
        drivers = self.work / "source/build/x86_64"
        command(QVM, "put", self.name, ROOT / "film/guest.sh", drivers / "fido-hid",
                drivers / "devh-link.so", *(self.work / name for name in
                ("keygate", "session-launcher", "service-clock", "service.policy.bin", "presence")), STAGE)
        self.sudo(f"chown 0 {STAGE} {STAGE}/* && {GUEST_SCRIPT} install")
        identity = command(QVM, "ssh", self.name, "uname -a")
        if not identity.startswith("QNX qnx "):
            raise RuntimeError("Unexpected guest identity")
        require_clear(identity, "guest identity")
        rows = self.sudo("pidin ar")
        driver = re.search(rf"^\s*(\d+)\s+{re.escape(STAGE)}/fido-hid\b", rows, re.M)
        self.driver = driver[1] if driver else None

    def bridge(self):
        return [self.work / "source/build/host/hidlinkd", self.ports["serial_link_tcp"],
                "--softkey", ROOT / "film/key.py", "--touch-file", self.work / "mode"]

    def terminal(self):
        env = ("PATH=/opt/keygate/bin:/sbin:/usr/sbin:/bin:/usr/bin "
               f"PS1={shlex.quote(PROMPT)} ENV= LC_ALL=C")
        remote = f"exec env SUDO_ASKPASS=/opt/keygate/bin/ask sudo -A env {env} sh -i"
        return ["sshpass", "-e", "ssh", "-tt", "-o", "LogLevel=ERROR",
                "-o", "StrictHostKeyChecking=no", "-o", "UserKnownHostsFile=/dev/null",
                "-o", "ConnectTimeout=8", "-p", self.ports["ssh_port"], "qnxuser@127.0.0.1", remote]


class Terminal:
    def __init__(self, cast):
        self.cast = cast
        self.screen = pyte.Screen(80, 24)
        self.stream = pyte.Stream(self.screen)
        self.lock = Lock()
        self.first_time = None
        self.text = ""

    @contextmanager
    def open(self, argv):
        recorder = ["asciinema", "rec", "-q", "--cols", "80", "--rows", "24",
                    "-c", shlex.join(argv), str(self.cast)]
        wrapper = ["script", "-q", "-e", "-E", "never", "-c", shlex.join(recorder), "/dev/null"]
        env = {**os.environ, "TERM": "xterm", "SHELL": "/bin/sh", "SSHPASS": "qnxuser"}
        with process(wrapper, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                     stderr=subprocess.STDOUT, env=env) as terminal:
            self.child = terminal
            reader = Thread(target=self.read, daemon=True)
            reader.start()
            yield self
        reader.join(timeout=5)
        if reader.is_alive():
            raise RuntimeError("Terminal reader is still running")

    def read(self):
        decoder = codecs.getincrementaldecoder("utf-8")("replace")
        while data := os.read(self.child.stdout.fileno(), 8192):
            now = monotonic()
            with self.lock:
                if self.first_time is None:
                    self.first_time = now
                chunk = decoder.decode(data)
                self.text += chunk
                self.stream.feed(chunk)

    def line(self, pattern, timeout=10):
        def find():
            with self.lock:
                if self.child.poll() is not None:
                    raise RuntimeError(f"Terminal closed before {pattern}: {self.text[-400:]!r}")
                return re.search(pattern, "\n".join(self.screen.display), re.M)
        try:
            return wait_for(find, pattern, timeout)
        except RuntimeError as error:
            raise RuntimeError(f"{error}. Terminal tail: {self.text[-400:]!r}") from error

    def prompt(self):
        def ready():
            with self.lock:
                cursor = self.screen.cursor
                return (cursor.x == len(PROMPT)
                        and self.screen.display[cursor.y].rstrip() == PROMPT.rstrip())
        wait_for(ready, "the shell prompt")

    def send(self, text):
        self.child.stdin.write((text + "\n").encode())
        self.child.stdin.flush()

    def origin(self):
        _, events = cast_data(self.cast)
        return self.first_time - events[0][0]


class AuditPage:
    def __init__(self, guest, raw):
        self.guest = guest
        self.log = guest.work / "audit.tsv"
        self.page = guest.work / "audit.html"
        self.browser = os.environ["KEYGATE_BROWSER"]
        self.folder = raw / "audit"
        self.full = raw / "full"
        self.folder.mkdir()
        self.frames = []
        self.full_frames = []

    def snapshot(self, count, full=False):
        def fetch():
            text = self.guest.sudo(f"{GUEST_SCRIPT} audit")
            rows = [row.split("\t") for row in text.splitlines()]
            if len(rows) < count:
                return False
            if tuple(tuple(row[2:]) for row in rows) != AUDIT_EVENTS[:count]:
                raise ValueError("The product audit rows differ from the recorded actions")
            self.log.write_text(text, encoding="ascii")
            return True

        wait_for(fetch, f"audit row count {count}")
        viewport, scale = ("1440,620", "1.25") if full else ("900,775", "1")
        folder, frames = (self.full, self.full_frames) if full else (self.folder, self.frames)
        folder.mkdir(exist_ok=True)
        path = folder / f"frame{len(frames):02}.png"
        command(sys.executable, ROOT / "src/audit/render.py", self.log, self.page)
        args = [self.browser, "--headless", "--no-sandbox", "--disable-gpu", "--mute-audio",
                "--disable-background-networking", "--hide-scrollbars", f"--force-device-scale-factor={scale}",
                f"--window-size={viewport}", f"--user-data-dir={self.guest.work / 'browser'}",
                f"--screenshot={path}", self.page.as_uri()]
        with process(args, stdout=subprocess.DEVNULL, stderr=subprocess.PIPE) as browser:
            _, error = browser.communicate(timeout=15)
            if browser.returncode or not path.is_file():
                raise RuntimeError(f"Browser capture returned {browser.returncode}: {error[-800:]!r}")
        name = path.name
        if frames:
            last = folder / frames[-1][1]
            if path.read_bytes() == last.read_bytes():
                path.unlink()
                name = last.name
        frames.append((monotonic(), name))

    def save(self, start):
        for folder, frames, origin in ((self.folder, self.frames, start),
                                       (self.full, self.full_frames, start + 42)):
            times = [[round(max(0, moment - origin), 6), name] for moment, name in frames]
            (folder / "frames.json").write_text(json.dumps(times, indent=2) + "\n", encoding="utf-8")


def scene(guest, mode):
    output = guest.work / "media"
    raw = output / "raw"
    raw.mkdir()
    terminal = Terminal(raw / "console.cast")
    page = AuditPage(guest, raw)
    page.snapshot(0)
    require_clear(page.page.read_text(encoding="utf-8").split("<body>", 1)[1], "audit page")
    with terminal.open(guest.terminal()):
        terminal.prompt()
        start = monotonic()
        terminal.send("uname -a")
        terminal.line(r"^QNX qnx ")
        at(start + 1.0)
        terminal.send("service locked")
        terminal.line(r"^CLOCK refused locked")
        page.snapshot(1)
        at(start + 3.0)
        terminal.send(f"keygate verify && service {SESSION_SECONDS}")
        wait_for((guest.work / "waiting").is_file, "key touch request")
        sleep(0.65)
        (guest.work / "touch").touch()
        terminal.line(r"^VERIFIED [0-9a-f]{64}")
        terminal.line(r"^SESSION ready \d+ \d+")
        page.snapshot(3)
        if monotonic() > start + 8:
            raise RuntimeError("Unlock must appear before the opening clip ends")
        print("Captured lock, verification and session open.")

        at(start + 11)
        terminal.send("clock")
        terminal.line(r"^CLOCK allowed")
        page.snapshot(4)
        print("Captured the allowed action.")

        terminal.line(r"^SESSION expired", timeout=30)
        page.snapshot(5)
        sleep(0.6)
        terminal.send("clock")
        terminal.line(r"^CLOCK refused expired")
        page.snapshot(6)
        at(start + 29)
        terminal.send("quit")
        terminal.prompt()
        print("Captured expiry and the refused action.")

        terminal.send(r"printf '\033[2J\033[H'")
        terminal.prompt()
        at(start + 31)
        mode.write_text("different\n", encoding="ascii")
        terminal.send(f"keygate verify; service {SESSION_SECONDS} # Different key")
        terminal.line(r"^Refused: key did not answer")
        terminal.line(r"^SESSION refused verification")
        terminal.prompt()
        page.snapshot(7)

        # Save the next signed answer without advancing the verifier's counter.
        # The direct verifier call does not add a launcher audit row.
        mode.write_text("capture\n", encoding="ascii")
        withheld = run(QVM, "sudo", guest.name, "/opt/keygate/bin/keygate verify")
        if (withheld.returncode != 1 or withheld.stdout
                or "Refused: key did not answer" not in withheld.stderr.splitlines()):
            raise RuntimeError("Could not capture the withheld answer for replay")

        at(start + 36)
        mode.write_text("replay\n", encoding="ascii")
        terminal.send(f"keygate verify; service {SESSION_SECONDS} # Replay prior answer")
        terminal.line(r"^Refused: signature")
        terminal.prompt()
        page.snapshot(8)
        refusal_still = round(page.frames[-1][0] - start - 30 + 0.4, 3)
        at(start + 40)
        page.snapshot(8, full=True)
        at(start + 45)
        page.snapshot(8, full=True)
        print("Captured both refusal cases and all eight audit rows.")

        at(start + 49)
        terminal.send("exit")
        if terminal.child.wait(timeout=10):
            raise RuntimeError("Recorded terminal exited with a nonzero status")

    page.save(start)
    cast_origin = terminal.origin() - start
    for index, (first, duration) in enumerate(((0, 10), (10, 8), (18, 12), (30, 12), (42, 7))):
        stem = CLIPS[index]
        record = {"cast": "raw/console.cast", "frames": "raw/audit", "start": first,
                  "duration": duration, "cast_origin": round(cast_origin, 6)}
        if index == 3:
            record["still"] = refusal_still
        if index == 4:
            record["frames"] = "raw/full"
        (output / f"{stem}.source.json").write_text(json.dumps(record, indent=2) + "\n", encoding="utf-8")


def capture(work, name):
    mode = work / "mode"
    mode.write_text("normal\n", encoding="ascii")
    with machine(name):
        guest = Guest(name, work)
        guest.install()
        try:
            with (work / "bridge.log").open("w") as log, process(
                guest.bridge(), stdout=log, stderr=subprocess.STDOUT
            ):
                guest.sudo(f"{STAGE}/presence present")
                guest.sudo("/opt/keygate/bin/keygate enroll")
                scene(guest, mode)
        finally:
            if guest.driver:
                guest.sudo(f"kill {guest.driver}")


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, signal.default_int_handler)
    try:
        capture(Path(sys.argv[1]), sys.argv[2])
    except (ValueError, RuntimeError, OSError, subprocess.SubprocessError) as error:
        sys.exit(f"FAIL capture: {error}")
