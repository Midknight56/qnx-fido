# Entry 7 gate with the repo copy of tools/qvm, 2 Dec 2026

Commit 5553820. Command: `bash scripts/build.sh && bash scripts/gate.sh <name>`.

## Run 1: default mode

| Test | Check | Result |
| --- | --- | --- |
| T0 | 64 bytes from host to guest client | PASS |
| T1 | Host framing and channels | PASS |
| BR | Host bridge answers INIT and PING with the software key | PASS |
| T2 | 10000 report exchanges | PASS |
| IDLE | Software key stays registered for 30 idle seconds | PASS |
| T3 | Channel allocation and 1024 byte echo | PASS |
| T4 | Key version info through the port | PASS |
| T5 | Local unlock and refusal cases | PASS |
| T6 | Rights before, during and after a session | PASS |
| T7 | 100000 transactions, removal and lost replies | PASS |

Exit 0.

## Run 2: no root, as on a judge PC

`QVM_MODE=daemon QVM_STATE=<new empty folder> bash scripts/gate.sh <name>`

| Test | Check | Result |
| --- | --- | --- |
| T0 | 64 bytes from host to guest client | PASS |
| T1 | Host framing and channels | PASS |
| BR | Host bridge answers INIT and PING with the software key | PASS |
| T2 | 10000 report exchanges | PASS |
| IDLE | Software key stays registered for 30 idle seconds | PASS |
| T3 | Channel allocation and 1024 byte echo | PASS |
| T4 | Key version info through the port | PASS |
| T5 | Local unlock and refusal cases | PASS |
| T6 | Rights before, during and after a session | PASS |
| T7 | 100000 transactions, removal and lost replies | PASS |

Exit 0. All 8 machines ran in daemon mode. No systemd unit was made. No machine was left running.
