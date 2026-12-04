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


CLOSED_LOCK = '<path d="M20 29v-10a12 12 0 0 1 24 0v10"/>'
OPEN_LOCK = '<path d="M20 29v-10a12 12 0 0 1 23.5-3.4"/>'
BAD_RESULTS = {"refused", "refused_locked", "refused_expired", "error", "unexpected_allowed"}


def lock_state(rows):
    """Read the lock state from the audit rows: it is open only after a session opened."""
    sessions = [row[3] for row in rows if row[2] == "session"]
    checks = [row[3] for row in rows if row[2] == "verification"]
    unlocked = bool(sessions) and sessions[-1] == "opened"
    if unlocked:
        note = "Service mode is on."
    elif sessions:
        note = "Service mode is off."
    else:
        note = "No service session yet."
    touch = "none" if not checks else "passed" if checks[-1] == "allowed" else "failed"
    return {
        "unlocked": unlocked,
        "note": note,
        "touch": touch,
        "passed": checks.count("allowed"),
        "failed": len(checks) - checks.count("allowed"),
        "sessions": sessions.count("opened"),
        "records": len(rows),
    }


PAGE_STYLE = """
:root {
  --page: #f4f5f7; --panel: #ffffff; --text: #1b1f24; --muted: #4a525c; --edge: #c5cbd3;
  --unlock: #0b7a3e; --locked: #c8102e;
  --mono: ui-monospace, "SFMono-Regular", Menlo, Consolas, monospace;
}
* { box-sizing: border-box; }
body { margin: 0; background: var(--page); color: var(--text);
       font: 1rem/1.5 system-ui, "Segoe UI", sans-serif; }
.shell { max-width: 96rem; margin: 0 auto; padding: 0.75rem 1rem; min-height: 100vh;
         display: flex; flex-direction: column; }
.top { display: flex; align-items: baseline; gap: 1rem; flex-wrap: wrap; margin-bottom: 0.75rem;
       padding-bottom: 0.4rem; border-bottom: 3px solid var(--text); }
h1 { margin: 0; font-size: 1.75rem; letter-spacing: 0.02em; }
.top p { margin: 0; color: var(--muted); }
.halves { display: grid; gap: 0.75rem; align-items: stretch; flex: 1; grid-template-rows: auto 1fr; }
.lock { background: var(--panel); border: 1px solid var(--edge); border-top: 8px solid var(--locked);
        padding: 0.75rem 1rem; display: grid; grid-template-columns: auto minmax(0, 1fr) auto;
        align-items: center; gap: 0 1rem; }
.lock.unlocked { border-top-color: var(--unlock); }
.badge { grid-row: span 2; width: 4.5rem; height: 4.5rem; background: var(--locked); display: grid;
         place-items: center; }
.unlocked .badge { background: var(--unlock); }
.badge svg { width: 3.2rem; height: 3.2rem; fill: none; stroke: #fff; stroke-width: 6;
             stroke-linecap: square; }
.badge svg rect { fill: #fff; stroke: none; }
.badge svg circle { fill: var(--locked); stroke: none; }
.unlocked .badge svg circle { fill: var(--unlock); }
.state { margin: 0; align-self: end; font-size: 2.3rem; font-weight: 800; line-height: 1;
         letter-spacing: 0.03em; color: var(--locked); }
.unlocked .state { color: var(--unlock); }
.note { margin: 0; align-self: start; color: var(--muted); font-size: 1.05rem; }
.facts { grid-column: 3; grid-row: 1 / span 2; margin: 0; padding: 0; display: grid;
         grid-template-columns: repeat(2, 10rem); gap: 0.25rem 1rem; }
.facts div { border-top: 1px solid var(--edge); padding-top: 0.2rem; }
.facts dt { font-size: 0.7rem; color: var(--muted); text-transform: uppercase; letter-spacing: 0.06em; }
.facts dd { margin: 0; font-size: 1.4rem; line-height: 1.3; font-weight: 700; font-family: var(--mono); }
.facts .good { color: var(--unlock); }
.facts .bad { color: var(--locked); }
.log { background: var(--panel); border: 1px solid var(--edge); padding: 0.75rem 1rem; min-width: 0; }
h2 { margin: 0 0 0.25rem; font-size: 1.2rem; }
.log p { margin: 0 0 0.5rem; color: var(--muted); font-size: 0.9rem; }
code { font-family: var(--mono); }
table { width: 100%; border-collapse: collapse; }
th, td { padding: 0.45rem 0.6rem; text-align: left; border-bottom: 1px solid var(--edge); vertical-align: top; }
th { font-size: 0.75rem; text-transform: uppercase; letter-spacing: 0.06em; color: var(--muted);
     border-bottom: 2px solid var(--text); }
td { font-size: 0.9rem; }
td:nth-child(1) { font-family: var(--mono); white-space: nowrap; }
td:nth-child(2) { font-family: var(--mono); font-size: 0.78rem; overflow-wrap: anywhere; min-width: 17rem; }
td:nth-child(3) { font-family: var(--mono); }
td:nth-child(4) { font-family: var(--mono); font-weight: 700; }
tbody tr { border-left: 6px solid transparent; }
tr.ok { border-left-color: var(--unlock); }
tr.ok td:nth-child(4) { color: var(--unlock); }
tr.bad { border-left-color: var(--locked); }
tr.bad td:nth-child(4) { color: var(--locked); }
@media (min-width: 70rem) {
  .halves { grid-template-columns: minmax(22rem, 2fr) 3fr; grid-template-rows: 1fr; }
  .lock { grid-template-columns: 1fr; justify-items: start; padding: 1.25rem; gap: 0.6rem; align-content: start; }
  .badge { grid-row: auto; width: 9rem; height: 9rem; }
  .badge svg { width: 6.6rem; height: 6.6rem; }
  .state { font-size: 3.6rem; }
  .facts { grid-column: auto; grid-row: auto; width: 100%; grid-template-columns: repeat(2, 1fr);
           gap: 0.6rem 1rem; margin-top: 0.4rem; }
  .facts dd { font-size: 1.9rem; }
}
@media (max-width: 40rem) {
  .lock { grid-template-columns: auto 1fr; }
  .facts { grid-column: 1 / -1; grid-row: auto; grid-template-columns: repeat(2, 1fr); margin-top: 0.5rem; }
  th, td { padding: 0.35rem; overflow-wrap: anywhere; }
  td:nth-child(2) { min-width: 0; }
  td:nth-child(1) { white-space: normal; }
}
"""


def render(log):
    records = list(read_rows(log))
    rows = []
    for fields in records:
        cells = "".join(f"<td>{html.escape(value)}</td>" for value in fields)
        kind = "bad" if fields[3] in BAD_RESULTS else "ok"
        rows.append(f'<tr class="{kind}">{cells}</tr>')
    body = "\n".join(rows)
    empty = "<p>No audit records.</p>" if not rows else ""
    state = lock_state(records)
    word = "UNLOCKED" if state["unlocked"] else "LOCKED"
    css_class = "lock unlocked" if state["unlocked"] else "lock"
    shackle = OPEN_LOCK if state["unlocked"] else CLOSED_LOCK
    touch_class = {"passed": "good", "failed": "bad"}.get(state["touch"], "")
    return f"""<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>Keygate audit</title>
<style>{PAGE_STYLE}</style>
</head>
<body>
<main class="shell">
<header class="top"><h1>Keygate</h1><p>Service access audit</p></header>
<div class="halves">
<section class="{css_class}" aria-label="Lock state">
<div class="badge" aria-hidden="true"><svg viewBox="0 0 64 64">{shackle}<rect x="12" y="29" width="40" height="28"/><circle cx="32" cy="43" r="4.5"/></svg></div>
<p class="state">{word}</p>
<p class="note">{state["note"]}</p>
<dl class="facts">
<div><dt>Last key touch</dt><dd class="{touch_class}">{state["touch"]}</dd></div>
<div><dt>Records</dt><dd>{state["records"]}</dd></div>
<div><dt>Key checks passed</dt><dd class="good">{state["passed"]}</dd></div>
<div><dt>Key checks failed</dt><dd class="bad">{state["failed"]}</dd></div>
</dl>
</section>
<section class="log">
<h2>Audit log</h2>
<p>The key column shows the credential digest. <code>none</code> means no verified key.</p>
{empty}
<table aria-label="Service access records">
<thead><tr><th scope="col">Time (UTC)</th><th scope="col">Key</th><th scope="col">Action</th><th scope="col">Result</th></tr></thead>
<tbody>
{body}
</tbody>
</table>
</section>
</div>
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
