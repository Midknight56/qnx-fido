# Keygate

One touch of a security key opens a timed service session on QNX 8.0, checked on the machine itself. [Build](../../BUILD.md)
<!-- 100 characters -->

## Judging criteria at a glance

**Technological Implementation.** Keygate uses the QNX HID driver kit to register a FIDO security key and expose it at `/dev/fido/0`. The driver assembles key messages across multiple reports. 100000 transactions passed with 0 framing errors. Check it: the [registration module](../../src/devh-link/link_module.c), [device driver](../../src/fido-hid/qnx/fido_hid.c) [packet code](../../src/fido-hid/core/ctaphid.c) and the [load test](../../evidence/7-H/t7-after.txt).

**Design.** Enrol a key once. Each unlock asks for a fresh signed answer, checks touch and saves the new counter before accepting it. A prior answer, a repeated counter and an answer without touch are all refused. In the saved run the stored counter only rose, to 7. Check it: [enrolment and verification](../../src/keygate/keygate.c) and the [local verification results](../../evidence/7-F/t5-after.txt).

**Potential Impact.** The user is a field service technician who opens a service mode on a car, a pump or a factory controller. That mode is often guarded by one shared password: CISA advisory ICSA-24-137-06 names "undocumented users and credentials" in an industrial device, and UK law since 29 Apr 2024 says a password must be "unique per product". No one has counted how many service tools share a password, so we give no number. Credential abuse was the first step in 22% of the 12,195 breaches in Verizon's 2025 report. A shared password cannot say who used it, and a root shell stays open until someone closes it. With Keygate each technician holds their own key: from key touch to an open service session took 0.096082 s (median of 20 runs on the QEMU guest, including the host bridge). The end of the session does not depend on a timer thread: the deadline is the timeout of one poll call in a small trusted launcher, the right to set the clock is a QNX security policy type, and the key driver is a user space resource manager in its own process, apart from the verifier. Against a 100 ms limit written before the runs, Keygate's own launcher on the QEMU guest ended 20 of 20 sessions with the tool gone in time: median 1.940 ms and worst 2.205 ms after the deadline. [Expiry runs](../../evidence/7-N/expiry-latency.txt) 14 audit rows match every attempt. Check it: the [sources](../../docs/research/IMPACT-SOURCES.md), the [timing runs](../../evidence/7-L/t8-touch-to-session.txt), the [session launcher](../../src/session/launcher.c) and the [session test](../../evidence/7-G/t6-after.txt).

**Innovation & AI Creativity.** The bridge carries the same security key reports from a software key or a raw host device. A judge can try the full key check with no physical key. QNX security policy types do the gating: the service tool runs as a non root user, and the launcher starts it under the unlocked type only after the key check, so its right to set the clock comes from the policy and ends with the session. No AI is used: a login check must give the same answer every time for the same key and counter, and a guess has no place in it. All 10 gate rows passed in each of 3 runs on fresh machines, and with no root all 8 fresh test machines passed. Check it: the [bridge](../../host/hidlinkd/main.c), the [software key](../../host/hidlinkd/softkey.py) the [build guide](../../BUILD.md) the [entry gate](../../evidence/gate/gate-3-runs-2026-12-03-076056f.md) and the [no root run](../../evidence/gate/gate-2026-12-02-repo-qvm.md).

## In short

Keygate checks a technician's security key on QNX 8.0, on the machine itself. One touch of the key opens a timed service session. When the time ends, the rights are gone. Every unlock and refusal is written to an audit log. [Build](../../BUILD.md)

## What it does

Enrol a key once with `keygate enroll`. To unlock, `keygate verify` sends a fresh challenge, waits for touch and checks the signed answer. It accepts only a higher counter, and it saves the new counter before it accepts. [Verifier](../../src/keygate/keygate.c) [Unlock and refusal checks](../../evidence/7-F/t5-after.txt)

The session launcher starts the service tool with its rights for a set number of seconds. When the time ends it removes the tool and the rights. The audit page lists each attempt with the key digest. [Session launcher](../../src/session/launcher.c) [Audit](../../src/audit/audit.c) [Session checks](../../evidence/7-G/t6-after.txt)

## How it was built

A module for the QNX HID server registers the key as a HID device and passes reports in both directions. [Link module](../../src/devh-link/link_module.c) [Report checks](../../evidence/7-B/t2-after.txt)

A resource manager built on the QNX HID client library opens the key and creates `/dev/fido/0`. It splits and joins key messages across 64 byte reports, keeps channels apart, and handles keep alive, cancel and removal. [Device driver](../../src/fido-hid/qnx/fido_hid.c) [Message framing](../../src/fido-hid/core/ctaphid.c) · [Report size](../../src/fido-hid/core/ctaphid.h)

The libfido2 library is fetched and built for QNX with one new transport file that talks to `/dev/fido/0`. QNX security policy types keep the service tool locked until the launcher grants its rights. [Library build](../../src/libfido2-qnx/build.sh) [Transport](../../patches/01-qnx-transport.patch) [Policy](../../policy/service.policy)

## Challenges

The judge path and the checks use a software key on the host, with touch set by the check. It has not yet been tested with a physical security key. The rig needs no USB setup: a host bridge carries the reports over a serial link. [Bridge](../../host/hidlinkd/main.c) [Build guide](../../BUILD.md)

The load check first failed because the stock key signed a reply where the check expected a refusal for missing touch. The check now drives touch itself, and every expected refusal matched. [Fault and load checks](../../evidence/7-H/t7-after.txt)

## What we learned

A security check is only as strong as its counter. Keygate refuses a repeated counter and keeps the old credential when a write fails part way. [Unlock and refusal checks](../../evidence/7-F/t5-after.txt)

A judge's PC has no root and no service manager. We ran the whole check that way, from an empty folder, and every row passed. [No root run](../../evidence/gate/gate-2026-12-02-repo-qvm.md) The entry gate then passed all 10 rows in each of 3 runs on fresh machines, on commit 076056f. [Entry gate](../../evidence/gate/gate-3-runs-2026-12-03-076056f.md)

## What is next

Test with a physical security key and on a board. Add more than one enrolled key per machine.

## Built with

- QNX
- C
- Python
- libfido2
- libcbor
- QEMU

## Codelab

Log in to a QNX device with a security key. [`codelab/log-in-to-a-qnx-device-with-a-security-key/log-in-to-a-qnx-device-with-a-security-key.md`](../../codelab/log-in-to-a-qnx-device-with-a-security-key/log-in-to-a-qnx-device-with-a-security-key.md)

## Video guide

- 0:00 One touch of a security key opens service mode on QNX. [Captions](../../evidence/film/captions.srt)
- 0:10 The service action works only inside the session. [Captions](../../evidence/film/captions.srt)
- 0:18 When the timer ends, the rights are gone. [Captions](../../evidence/film/captions.srt)
- 0:30 A wrong key or a replayed answer is refused. [Captions](../../evidence/film/captions.srt)
- 0:42 Every unlock and refusal is in the audit log. [Captions](../../evidence/film/captions.srt)
- 0:49 Every test passes on a fresh boot. [Captions](../../evidence/film/captions.srt)