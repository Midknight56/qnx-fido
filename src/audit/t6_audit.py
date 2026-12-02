# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
import hashlib
import sys
from datetime import datetime
from html.parser import HTMLParser
from pathlib import Path


class Table(HTMLParser):
    def __init__(self):
        super().__init__()
        self.rows = []
        self.row = None
        self.cell = None

    def handle_starttag(self, tag, attrs):
        if tag == "tr":
            self.row = []
        if tag in ("th", "td"):
            self.cell = ""

    def handle_data(self, data):
        if self.cell is not None:
            self.cell += data

    def handle_endtag(self, tag):
        if tag in ("th", "td"):
            self.row.append(self.cell)
            self.cell = None
        if tag == "tr":
            self.rows.append(self.row)


def read_bytes(path):
    return bytes(map(int, Path(path).read_text().split()))


def main(log, page, id_size, id_bytes):
    credential_id = read_bytes(id_bytes)
    assert len(credential_id) == int.from_bytes(read_bytes(id_size), "big") > 0
    key = hashlib.sha256(credential_id).hexdigest()
    expected = [
        ("none", "clock_write", "refused_locked"),
        *(("none", "verification", "refused"),) * 7,
        (key, "verification", "allowed"),
        (key, "session", "opened"),
        (key, "clock_write", "allowed"),
        (key, "session", "expired"),
        (key, "clock_write", "refused_expired"),
        ("none", "clock_write", "refused_locked"),
    ]
    rows = [line.split("\t") for line in Path(log).read_text().splitlines()]
    assert [tuple(row[1:]) for row in rows] == expected, "audit events differ from the attempts"
    for row in rows:
        datetime.strptime(row[0], "%Y-%m-%dT%H:%M:%SZ")

    table = Table()
    table.feed(Path(page).read_text())
    assert table.rows == [["Time (UTC)", "Key", "Action", "Result"], *rows]
    print("PASS T6: 14 audit rows and page match the attempts and enrolled key digest")


if __name__ == "__main__":
    main(*sys.argv[1:])
