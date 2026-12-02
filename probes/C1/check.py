#!/usr/bin/env python3
"""Check client output and the bytes logged by the module on the guest."""

import re
import sys
from pathlib import Path


def check(client, module):
    problems = []
    collections = re.findall(r"^Collection page=0xF1D0 usage=0x0001$", client, re.M)
    if len(collections) != 1:
        problems.append(f"C1: expected one FIDO collection, saw {len(collections)}")

    reports = [line for line in client.splitlines() if line.startswith("Input ")]
    payloads = [re.fullmatch(r"Input len=64 data=([0-9a-f]{2})" + "00" * 63, line)
                for line in reports]
    if len(reports) < 3:
        problems.append(f"C1: expected at least three input reports, saw {len(reports)}")
    elif not all(payloads):
        problems.append("C1: input report size or payload is wrong")
    else:
        counters = [int(payload[1], 16) for payload in payloads]
        if any((first + 1) % 256 != second for first, second in zip(counters, counters[1:])):
            problems.append("C1: input counters are not consecutive")

    if "Sent output len=64" not in client.splitlines():
        problems.append("C2: client did not send a 64 byte output report")
    expected = f"Output id=0 type=9 len=64 data={bytes(range(64)).hex()}"
    if module.splitlines() != [expected]:
        problems.append("C2: module did not log exactly the expected 64 bytes")

    if problems:
        for problem in problems:
            print(f"FAIL {problem}")
        return 1

    print(f"PASS C1: one FIDO collection, {len(reports)} consecutive 64 byte input reports")
    print("PASS C2: all 64 output bytes matched")
    return 0


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("usage: check.py CLIENT_OUTPUT MODULE_OUTPUT")
    sys.exit(check(*(Path(path).read_text() for path in sys.argv[1:])))
