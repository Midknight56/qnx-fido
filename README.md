# Keygate

A technician proves they hold the enrolled security key on the device itself, and only then does the service tool get its rights.

## Judging criteria at a glance

**Technological Implementation.** Keygate uses the QNX HID driver kit to register a FIDO security key and expose it at `/dev/fido/0`. The driver assembles key messages across multiple reports. 100000 transactions passed with 0 framing errors. Check it: the [registration module](src/devh-link/link_module.c), [device driver](src/fido-hid/qnx/fido_hid.c) [packet code](src/fido-hid/core/ctaphid.c) and the [load test](evidence/7-H/t7-after.txt).

**Design.** Enrol a key once. Each unlock asks for a fresh signed answer, checks touch and saves the new counter before accepting it. A prior answer, a repeated counter and an answer without touch are all refused. In the saved run the stored counter only rose, to 7. Check it: [enrolment and verification](src/keygate/keygate.c) and the [local verification results](evidence/7-F/t5-after.txt).

**Potential Impact.** The user is a field service technician who opens a service mode on a car, a pump or a factory controller. That mode is often guarded by one shared password: CISA advisory ICSA-24-137-06 names "undocumented users and credentials" in an industrial device, and UK law since 29 Apr 2024 says a password must be "unique per product". Built in logins are not rare: of the industrial control advisories US CISA published in 2025, 18 of 482 (3.7%) name hard coded or default credentials, and in 2024, 22 of 409 (5.4%). No one has counted how many field units share one password, so we give no number for that. Credential abuse was the first step in 22% of the 12,195 breaches in Verizon's 2025 report. A shared password cannot say who used it, and a root shell stays open until someone closes it. With Keygate each technician holds their own key: from key touch to an open service session took 0.096082 s (median of 20 runs on the QEMU guest, including the host bridge). The end of the session does not depend on a timer thread: the deadline is the timeout of one poll call in a small trusted launcher, the right to set the clock is a QNX security policy type, and the key driver is a user space resource manager in its own process, apart from the verifier. Against a 100 ms limit written before the runs, Keygate's own launcher on the QEMU guest ended 20 of 20 sessions with the tool gone in time: median 1.940 ms and worst 2.205 ms after the deadline. [Expiry runs](evidence/7-N/expiry-latency.txt) 14 audit rows match every attempt. Check it: the [sources](docs/research/IMPACT-SOURCES.md), the [timing runs](evidence/7-L/t8-touch-to-session.txt), the [session launcher](src/session/launcher.c) and the [session test](evidence/7-G/t6-after.txt).

**Innovation & AI Creativity.** The bridge carries the same security key reports from a software key or a raw host device. A judge can try the full key check with no physical key. QNX security policy types do the gating: the service tool runs as a non root user, and the launcher starts it under the unlocked type only after the key check, so its right to set the clock comes from the policy and ends with the session. No AI is used: a login check must give the same answer every time for the same key and counter, and a guess has no place in it. All 10 gate rows passed in each of 3 runs on fresh machines, and with no root all 8 fresh test machines passed. Check it: the [bridge](host/hidlinkd/main.c), the [software key](host/hidlinkd/softkey.py) the [build guide](BUILD.md) the [entry gate](evidence/gate/gate-3-runs-2026-12-03-076056f.md) and the [no root run](evidence/gate/gate-2026-12-02-repo-qvm.md).

## In short

Keygate 0.1.0 checks a technician's security key locally on QNX 8.0. It gives a service launcher a verified credential identity. [Build](BUILD.md) · [Design](DESIGN.md)

## Try it

Set up the kit, image and host packages in the [build guide](BUILD.md). Then run this from the checkout in Bash.

```bash
bash evidence/7-I/judge-path.sh
```

## Check it

| Project check | Saved run |
| --- | --- |
| Fresh checkout, one command. Enrol one software key, accept it for unlock and refuse a different key. Then, on a second fresh guest, the clock request is refused, allowed in the session and refused after expiry. | [Judge path](evidence/7-I/judge-path.txt) |
| Packet framing and channels. A 1024 byte echo matches. | [T1](evidence/7-A/t1-after.txt) |
| Reports match in both directions across 10000 exchanges. The module registers again after a new connection. | [T2](evidence/7-B/t2-after.txt) |
| The driver handles queueing, cancel and key removal. | [T3](evidence/7-D/t3-after.txt) |
| The library reads the key version through the device. | [T4](evidence/7-E/t4-after.txt) |
| The verifier refuses a prior answer, a repeated counter and an answer without touch. | [T5](evidence/7-F/t5-after.txt) |
| The service tool can set the clock only inside a verified session. Rights end when the time ends. 14 audit rows match the attempts. | [T6](evidence/7-G/t6-after.txt) |
| Two clients sent 100000 requests with 0 framing errors and 0 left waiting. A silent key, removal and reconnection end with a clear status. | [T7](evidence/7-H/t7-after.txt) |
| Key touch to open session on QEMU test machines, 20 runs. Median 0.096082 s. | [T8](evidence/7-L/t8-touch-to-session.txt) |
| Deadline to service tool gone on QEMU test machines, 20 sessions, limit 100 ms set before the runs. 20 of 20 inside, worst 2.205 ms. | [T9](evidence/7-N/expiry-latency.txt) |
| All 10 rows passed in each of 3 runs on fresh machines, on commit 076056f, with 2 to 5 other guests running. An earlier gate on 8633fb4 also passed. | [Entry gate](evidence/gate/gate-3-runs-2026-12-03-076056f.md) · [Earlier gate](evidence/gate/gate-3-runs-2026-12-03.md) |

Find the full [design](DESIGN.md) and the [module codelab](codelab/log-in-to-a-qnx-device-with-a-security-key/log-in-to-a-qnx-device-with-a-security-key.md).

## Limits

The judge path uses a software key with touch represented by its test state. The rig needs no USB setup. A physical key and a board still need testing. This demo ends when the verifier accepts or refuses the key.

The project uses the [Apache 2.0 licence](LICENSE). The fetched libraries keep their own licences. See the [notices](NOTICE).
