# Keygate design 0.1.0

Keygate verifies a technician's security key on the machine. A trusted launcher can use the result as the signal to grant service access.

## Report path

```text
Software key or raw host device
  <-> hidlinkd
  <-> local socket and the second guest serial port
  <-> devh-link.so
  <-> io-hid
  <-> fido-hid through libhiddi
  <-> /dev/fido/0
  <-> libfido2 with the QNX transport
  <-> keygate
```

The [host bridge](host/hidlinkd/main.c) sends a descriptor and passes reports in both directions. The [link module](src/devh-link/link_module.c) opens `/dev/ser2`. It registers the FIDO descriptor with `io-hid`. FIDO is the security key protocol family. The HID usage page is `0xF1D0`. HID means Human Interface Device.

The [driver](src/fido-hid/qnx/fido_hid.c) finds that usage through `libhiddi` and presents the key at `/dev/fido/0`. The [library port](src/libfido2-qnx/hid_qnx.c) uses that path. It presents the reports libfido2 needs for its key commands. The build fetches libfido2 and libcbor at pinned revisions. CBOR is the compact data format used by those commands.

## Link frames

| Offset | Bytes | Field |
| --- | --- | --- |
| 0 | 1 | Type. 1 is descriptor. 2 is input from key to guest. 3 is output from guest to key. 4 is heartbeat. |
| 1 | 2 | Payload length. Most significant byte first. |
| 3 | Length | Descriptor or report. A heartbeat has no payload. |
| 3 + length | 1 | Check byte. The XOR of the full frame is zero. |

The [link header](include/hidlink_proto.h) defines the format. The module accepts the one FIDO descriptor in that header. It declares 64 byte input and output reports with no report ID. The module checks frame type, size and check byte. A bad frame or lost heartbeat removes the key. A fresh descriptor starts a new device session. The check byte detects some transfer errors. Trust in the host and the link is part of the rig.

## Key packets and device calls

The [packet code](src/fido-hid/core/ctaphid.c) runs CTAP HID, the key message format over HID. An opening packet has the channel, command, message length and up to 57 data bytes. Following packets have a sequence number and up to 59 data bytes. The code joins messages up to 7609 bytes. INIT asks for a channel and echoes the caller's random bytes. The driver handles keep alive, cancel and errors.

The [device header](include/fido_dev.h) defines the records in native byte order. The driver runs one transaction at a time per key and queues other requests. A transaction's deadline includes queue time. A fragment deadline limits gaps between packets. Keep alive can report progress within the original deadline.

| Call | What it does |
| --- | --- |
| `FIDO_DCMD_INFO` | Returns the interface version, key generation, presence, usage and report size. |
| `FIDO_DCMD_TRANSACTION` | Sends a command and data on a channel. Returns reply data and status in the same record. |
| `FIDO_DCMD_CANCEL` | Cancels the queued or active request on the same open file description. |
| `read` | Returns the current key state on a new open, then insert and remove events. Removal also ends pending transactions. |

## Enrolment and unlock

The [verifier](src/keygate/keygate.c) enrols one credential after checking a signed proof and the touch flag. The [store](src/keygate/credential.c) keeps the credential ID, public key and accepted counter in a private directory owned by root. The private signing key stays with the security key. The store locks each operation. An update writes and syncs a new file before replacing the old record.

For unlock, the verifier makes a fresh random challenge. It asks for an answer from the enrolled credential. It checks the ID, signature, relying party, touch flag and rising counter. It prints `VERIFIED` and the credential ID digest only after saving the new counter. The launcher must check the whole output and exit status before granting access.

T6 passed: the locked type cannot set the clock, seven bad verifier handoffs are refused, expiry removes the tool and its child, and 14 audit rows match the attempts. [T6](evidence/7-G/t6-after.txt) T7 passed: two clients sent 100000 requests with 0 framing errors and 0 left waiting, and a silent key, removal and reconnection end with a clear status. [T7](evidence/7-H/t7-after.txt) See the [policy probe](evidence/first-checks/C5b.md) for the separate locked and unlocked type check. The [judge path](BUILD.md) exercises the local verifier with two software keys. Physical key and board checks remain open.

## Who it is for

A field service technician who must open a service mode on a device in a car, a plant or a hospital. If that mode is guarded by a password known to many people, a log cannot say who opened it. With Keygate each technician holds their own key. The device checks it locally, with no network. The service tool runs as a non root user and gets the right to set the clock only from its policy type, only for the session, and the launcher stops it at the deadline. In our runs a session opened 0.096082 s after the key touch (median of 20, QEMU guest, host bridge included; [timing runs](evidence/7-L/t8-touch-to-session.txt)). Sources for the size of the problem are in [the impact sources](docs/research/IMPACT-SOURCES.md).
