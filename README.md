# Judging criteria at a glance

**Technological Implementation.** Keygate uses the QNX HID driver kit to register a FIDO security key and expose it at `/dev/fido/0`. The driver assembles key messages across multiple reports. See the [registration module](src/devh-link/link_module.c), [device driver](src/fido-hid/qnx/fido_hid.c) and [packet code](src/fido-hid/core/ctaphid.c).

**Design.** Enrol a key once. Each unlock asks for a fresh signed answer, checks touch and saves the new counter before accepting it. See [enrolment and verification](src/keygate/keygate.c) and the [local verification results](evidence/7-F/t5-after.txt).

**Potential Impact.** A technician can prove they hold the enrolled key on the machine itself. This gives a service app a way to move away from shared passwords. See the [local verification flow](src/keygate/README.md) and the [different key refusal](evidence/7-I/judge-path.txt).

**Innovation & AI Creativity.** The bridge carries the same security key reports from a software key or a raw host device. A judge can try the full key check with no physical key. See the [bridge](host/hidlinkd/main.c), the [software key](host/hidlinkd/softkey.py) and the [build guide](BUILD.md).

## In short

Keygate 0.1.0 checks a technician's security key locally on QNX 8.0. It gives a service launcher a verified credential identity.

## Try it

Set up the kit, image and host packages in the [build guide](BUILD.md). Then run this from the checkout in Bash.

```bash
bash evidence/7-I/judge-path.sh
```

## Check it

| Project check | Saved run |
| --- | --- |
| Fresh checkout. Enrol one software key, accept it for unlock and refuse a different key. | [Judge path](evidence/7-I/judge-path.txt) |
| Packet framing and channels. A 1024 byte echo matches. | [T1](evidence/7-A/t1-after.txt) |
| Reports match in both directions across 10000 exchanges. The module registers again after a new connection. | [T2](evidence/7-B/t2-after.txt) |
| The driver handles queueing, cancel and key removal. | [T3](evidence/7-D/t3-after.txt) |
| The library reads the key version through the device. | [T4](evidence/7-E/t4-after.txt) |
| The verifier refuses a prior answer, a repeated counter and an answer without touch. | [T5](evidence/7-F/t5-after.txt) |

Find the full [design](DESIGN.md) and the [module codelab](codelab/log-in-to-a-qnx-device-with-a-security-key/log-in-to-a-qnx-device-with-a-security-key.md).

## Limits

The judge path uses a software key with touch represented by its test state. The rig needs no USB setup. A physical key and a board still need testing. This demo ends when the verifier accepts or refuses the key.

Timed service access: the service tool cannot set the clock while locked, can after the key check, and cannot again when the session time ends. Every attempt is in the audit log. See [T6](evidence/7-G/t6-after.txt).

Faults and load: two clients sent 100000 requests with 0 framing errors and 0 requests left waiting. Refused answers, a silent key, removal during a request and reconnection all end with a clear status. See [T7](evidence/7-H/t7-after.txt).

The project uses the [Apache 2.0 licence](LICENSE). The fetched libraries keep their own licences. See the [notices](NOTICE).
