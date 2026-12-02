# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0

import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "probes" / "C3"))
from softkey import REPORT_SIZE, SoftKey


def main(binary):
    key = SoftKey()
    with subprocess.Popen([binary], stdin=subprocess.PIPE, stdout=subprocess.PIPE) as test:
        while report := test.stdout.read(REPORT_SIZE):
            for reply in key.receive(report):
                test.stdin.write(reply)
            test.stdin.flush()
        return test.wait()


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
