# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
import argparse
import html
import os
import re
from datetime import datetime
from pathlib import Path


RESULTS = {
    "verification": {"allowed", "refused"},
    "session": {"opened", "expired", "closed", "error"},
    "clock_write": {"allowed", "refused_locked", "refused_expired", "error", "unexpected_allowed"},
}


def read_rows(log):
    with log.open(encoding="ascii") as stream:
        for number, line in enumerate(stream, 1):
            fields = line.removesuffix("\n").split("\t")
            if len(fields) != 4 or not line.endswith("\n"):
                raise ValueError(f"Invalid audit row {number}")
            stamp, key, action, result = fields
            if (not re.fullmatch(r"\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z", stamp)
                    or not re.fullmatch(r"none|[0-9a-f]{64}", key)
                    or result not in RESULTS.get(action, ())):
                raise ValueError(f"Invalid audit row {number}")
            datetime.strptime(stamp, "%Y-%m-%dT%H:%M:%SZ")
            yield fields


def render(log):
    rows = []
    for fields in read_rows(log):
        cells = "".join(f"<td>{html.escape(value)}</td>" for value in fields)
        rows.append(f"<tr>{cells}</tr>")
    body = "\n".join(rows)
    empty = "<p>No audit records.</p>" if not rows else ""
    return f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Keygate audit</title>
<style>
body {{ margin: 2rem auto; padding: 0 1rem; max-width: 72rem;
       font: 1rem/1.5 system-ui, sans-serif; background: #f8fafc; color: #142332; }}
h1 {{ margin-bottom: 0.25rem; }}
p {{ margin-top: 0; }}
table {{ width: 100%; border-collapse: collapse; background: #fff; }}
th, td {{ padding: 0.6rem; text-align: left; border-bottom: 1px solid #bdc9d6; }}
th {{ background: #e8eef5; }}
td:nth-child(2) {{ font-family: ui-monospace, monospace; overflow-wrap: anywhere; }}
tr:nth-child(even) {{ background: #f1f5f9; }}
@media (max-width: 40rem) {{
  th, td {{ padding: 0.35rem; overflow-wrap: anywhere; }}
  table {{ table-layout: fixed; }}
  th:nth-child(2) {{ width: 32%; }}
}}
</style>
</head>
<body>
<main>
<h1>Keygate audit</h1>
<p>The key column shows the credential digest. <code>none</code> means no verified key.</p>
{empty}
<table aria-label="Service access records">
<thead><tr><th scope="col">Time (UTC)</th><th scope="col">Key</th><th scope="col">Action</th><th scope="col">Result</th></tr></thead>
<tbody>
{body}
</tbody>
</table>
</main>
</body>
</html>
"""


def main():
    parser = argparse.ArgumentParser(description="Create a local Keygate audit page.")
    parser.add_argument("log", type=Path)
    parser.add_argument("page", type=Path)
    args = parser.parse_args()
    try:
        if args.page.exists() and args.page.samefile(args.log):
            raise ValueError("Use a separate file for the audit page")
        page = render(args.log)
        os.umask(0o077)
        args.page.write_text(page, encoding="utf-8")
    except (OSError, ValueError) as error:
        parser.exit(1, f"Audit page: {error}\n")


if __name__ == "__main__":
    main()
