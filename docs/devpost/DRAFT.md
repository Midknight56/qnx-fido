# Keygate

One touch of a security key opens a timed service session on QNX 8.0, checked on the machine itself. [Build](../../BUILD.md)
<!-- 100 characters -->

## Judging criteria at a glance

**Technological Implementation.** Keygate registers a FIDO security key in the QNX HID server and exposes it as `/dev/fido/0` through the HID client library. 100000 transactions passed with no framing errors. [Check it](../../evidence/7-H/t7-after.txt)

**Design.** Enrol a key once. Each unlock asks for a fresh signed answer, checks touch and saves the new counter before it accepts. In the saved run the stored counter only rose, to 7. [Check it](../../evidence/7-F/t5-after.txt)

**Potential Impact.** A technician proves they hold the enrolled key on the machine itself, so a service tool no longer needs a shared password. A timed session grants the service rights, and 14 audit rows match every attempt. [Check it](../../evidence/7-G/t6-after.txt)

**Innovation & AI Creativity.** The bridge carries the same key reports from a software key or a raw host device, so a judge can try the whole check with no physical key and no root. With no root, all 8 fresh test machines passed. [Check it](../../evidence/gate/gate-2026-12-02-repo-qvm.md)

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

A judge's PC has no root and no service manager. We ran the whole check that way, from an empty folder, and every row passed. [No root run](../../evidence/gate/gate-2026-12-02-repo-qvm.md)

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