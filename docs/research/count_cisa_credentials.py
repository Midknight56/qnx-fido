# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
"""Count US CISA industrial control advisories that name hard coded or default credentials.

Usage: python count_cisa_credentials.py CSAF_CHECKOUT
CSAF_CHECKOUT is a checkout of https://github.com/cisagov/CSAF with csaf_files/OT/white present.
"""

import json
import sys
from pathlib import Path

SHARED = {"CWE-798", "CWE-259", "CWE-1392", "CWE-1393"}


def main(root):
    for year in ("2024", "2025"):
        advisories = matches = 0
        for path in sorted((root / "csaf_files/OT/white" / year).glob("*.json")):
            document = json.loads(path.read_text(encoding="utf-8"))
            advisory = document["document"]["tracking"]["id"]
            if not advisory.upper().startswith("ICSA-"):
                continue
            advisories += 1
            weaknesses = {item.get("cwe", {}).get("id") for item in document.get("vulnerabilities", [])}
            if weaknesses & SHARED:
                matches += 1
                print(year, advisory, ",".join(sorted(weaknesses & SHARED)), document["document"]["title"])
        print(f"{year}: {matches} of {advisories} advisories ({100 * matches / advisories:.1f}%)")


if __name__ == "__main__":
    main(Path(sys.argv[1]))
