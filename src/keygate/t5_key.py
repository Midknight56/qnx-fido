# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Supply fixed negative cases to the local verification test."""

import argparse
import hashlib
from pathlib import Path
import struct
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "host/hidlinkd"))
from softkey import CommandError, Credential, SoftKey, sign


class TestKey(SoftKey):
    def __init__(self, mode_file):
        super().__init__()
        self.mode_file = mode_file
        self.other = None
        self.saved = None

    def get_assertion(self, request):
        mode = self.mode_file.read_text().strip()
        if mode == "different":
            if self.other is None:
                self.other = SoftKey()
                rp_id = request[1]
                other_id = hashlib.sha256(b"other T5 credential").digest()[:16]
                self.other.credentials[other_id] = Credential(rp_id)
            return self.other.get_assertion(request)
        if mode == "capture":
            self.saved = super().get_assertion(request)
            raise CommandError(0x27)
        if mode == "replay":
            return self.saved

        reply = super().get_assertion(request)
        credential = self.credentials[reply[1]["id"]]
        data = reply[2]
        signer = credential.key
        if mode == "bad_counter":
            data = data[:33] + struct.pack(">I", 1)
        if mode == "no_touch":
            data = data[:32] + b"\x00" + data[33:]
        if mode == "wrong_signer":
            signer = next(iter(self.other.credentials.values())).key
        if mode in ("bad_counter", "no_touch", "wrong_signer"):
            reply[2] = data
            reply[3] = sign(signer, data, request[2])
        return reply


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--touch-file", dest="mode_file", type=Path, required=True)
    key = TestKey(parser.parse_args().mode_file)
    while report := sys.stdin.buffer.read(64):
        replies = key.receive(report)
        if replies:
            sys.stdout.buffer.write(b"".join(replies))
            sys.stdout.buffer.flush()


if __name__ == "__main__":
    main()
