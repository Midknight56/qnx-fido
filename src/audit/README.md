# Keygate audit 0.1.0

The launcher appends to `/opt/keygate/var/audit.tsv`. Root owns the log
with mode `0600`. Each row has four fields separated by tabs.

| Field | Value |
| --- | --- |
| Time | Guest wall clock in UTC, the shared world time standard. |
| Key | SHA256 digest, a fixed length fingerprint of the credential ID. `none` means no verified key. |
| Action | `verification`, `session` or `clock_write`. |
| Result | Outcome of that action. |

The log records successful and refused verification, session changes and
clock writes. A request after expiry keeps the digest from that session.
Signing secrets, challenges and raw verifier messages stay outside the log.

Copy the log through a trusted admin path to a private directory. Use
Python 3.9 or newer to create a local audit page.

```bash
python3 src/audit/render.py /path/to/audit.tsv /path/to/audit.html
```

Open the generated page in a browser. It reads as a table and works offline.
Keep the page private along with its source log.
