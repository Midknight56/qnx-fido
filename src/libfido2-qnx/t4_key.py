# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
from pathlib import Path
import sys

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "host/hidlinkd"))
import softkey


class TracedKey(softkey.SoftKey):
    def receive(self, report):
        print("To key", report.hex(), file=sys.stderr, flush=True)
        replies = super().receive(report)
        for reply in replies:
            print("From key", reply.hex(), file=sys.stderr, flush=True)
        return replies


softkey.SoftKey = TracedKey
softkey.main()
