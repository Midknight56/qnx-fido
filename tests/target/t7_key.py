# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Hold, drop and count selected requests for T7."""

import argparse
from pathlib import Path
import select
import sys
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "src/keygate"))
from t5_key import TestKey
from softkey import PING, REPORT_SIZE


PER_CLIENT = 50000
FRAME_EDGES = (57, 58, 116, 117, 192)


class FaultKey(TestKey):
    def __init__(self, mode_file):
        super().__init__(mode_file)
        self.signals = mode_file.parent
        self.counts = [0, 0]
        self.channels = {}

    def held_reply(self, channel, code, data):
        (self.signals / "held").touch()
        release = self.signals / "release"
        until = time.monotonic() + 17
        while not release.is_file():
            if time.monotonic() >= until:
                raise RuntimeError("held request was never released")
            ready, _, _ = select.select([sys.stdin], [], [], 0.02)
            if ready and not release.is_file():
                raise RuntimeError("another request reached the key during the hold")
        return super().reply(channel, code, data)

    def count_load(self, channel, data):
        client = data[1]
        if client not in (1, 2):
            raise ValueError("invalid load client")
        sequence = int.from_bytes(data[2:6], "big")
        if sequence != self.counts[client - 1] or sequence >= PER_CLIENT:
            raise ValueError("duplicate or skipped load sequence")
        if self.channels.setdefault(client, channel) != channel:
            raise ValueError("load channel changed")
        if len(set(self.channels.values())) != len(self.channels):
            raise ValueError("load clients shared a channel")
        expected_length = FRAME_EDGES[(sequence // 128) % len(FRAME_EDGES)] if sequence % 128 == 0 else 16
        if len(data) != expected_length or any(
            byte != (client * 31 + sequence * 17 + i * 13) & 0xff
            for i, byte in enumerate(data[6:], start=6)
        ):
            raise ValueError("load request length or bytes differ")
        self.counts[client - 1] += 1
        if self.counts == [PER_CLIENT, PER_CLIENT]:
            (self.signals / "load-counts").write_text(" ".join(map(str, self.counts)))

    def reply(self, channel, code, data):
        if code == PING:
            if data == b"\xf1":
                (self.signals / "silent").touch()
                return []
            if data == b"\xf2":
                return self.held_reply(channel, code, data)
            if data == b"\xf3":
                raise RuntimeError("request with an expired queue deadline reached the key")
            if data == b"\xf4":
                (self.signals / "remove").touch()
                return []
            if data.startswith(b"L") and len(data) >= 6:
                self.count_load(channel, data)
        return super().reply(channel, code, data)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--touch-file", type=Path, required=True)
    key = FaultKey(parser.parse_args().touch_file)
    while report := sys.stdin.buffer.read(REPORT_SIZE):
        replies = key.receive(report)
        if replies:
            sys.stdout.buffer.write(b"".join(replies))
            sys.stdout.buffer.flush()


if __name__ == "__main__":
    main()
