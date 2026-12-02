# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Drive touch for the existing key and reuse its refusal fixtures."""

import argparse
from pathlib import Path
import sys
from time import monotonic, sleep

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "src/keygate"))
from t5_key import CommandError, TestKey


class FilmKey(TestKey):
    def get_assertion(self, request):
        if self.mode_file.read_text().strip() != "normal":
            return super().get_assertion(request)
        touch = self.mode_file.with_name("touch")
        touch.with_name("waiting").touch()
        deadline = monotonic() + 3
        while not touch.is_file():
            if monotonic() >= deadline:
                raise CommandError(0x27)
            sleep(0.02)
        self.saved = super().get_assertion(request)
        return self.saved


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--touch-file", type=Path, required=True)
    key = FilmKey(parser.parse_args().touch_file)
    while report := sys.stdin.buffer.read(64):
        replies = key.receive(report)
        if replies:
            sys.stdout.buffer.write(b"".join(replies))
            sys.stdout.buffer.flush()
