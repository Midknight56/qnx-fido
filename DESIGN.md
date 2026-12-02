# Keygate 0.1.0

Keygate is for a technician who needs temporary service access. The planned service checks a security key on the machine. The foundation carries one input report from a host program to a guest client. T0 checks the bytes at both ends.

## Parts

```text
Linux host                              QNX guest
software key or /dev/hidraw             service tool
          |                                  ^
       hidlinkd                           keygate
          |                                  |
    local TCP socket                   libfido2 and our transport
          |                                  |
     second serial port                /dev/fido/0
          |                                  |
      /dev/ser2                         fido-hid with libhiddi
          |                                  |
      devh-link.so ----------------------> io-hid
```

In T0 the host sender takes 64 bytes on standard input. A test client takes the place of the driver above `io-hid`. The rest of the diagram describes the work packages.

## Seven decisions

1. Carry the HID reports over the second serial port in the guest. HID means Human Interface Device. The rig needs no USB setup. On a board the driver could use the normal USB module. That route needs a board test.
2. Keep the security key packet code in plain C in `src/fido-hid/core/`. The host tests run without the guest kit.
3. Use libfido2 for security key commands and libcbor for their data format. Our transport connects them to the driver.
4. Send the descriptor first. It describes the reports. Then send each report in a frame with a type, length and check byte.
5. Start the host key from the project's Python key in `probes/C3/`. The first check exchanged INIT and PING. The software key used for enrolment still needs credential commands.
6. Keep credential IDs, public keys and accepted counters in a file owned by root. Give the service tool read access only where needed. The trusted verifier must persist counter updates. Private signing keys stay with the key.
7. Launch the service tool as `svc_unlocked` only after verification. Load the policy and give the trusted launcher the right to select this type. A locked tool starts as `svc_locked`. The C5b check on the main branch recorded a clock write refusal for the locked type and acceptance for the unlocked type. The locked process could not change its own type. C5 also recorded a fallback that drops and locks individual process rights at startup. T6 must prove session expiry.

## Link contract

The stream carries bytes in order. A read may return only part of a frame. Each connection starts with a descriptor from the host. Use port addresses on the local host only.

| Offset | Bytes | Field |
| --- | --- | --- |
| 0 | 1 | Type. 1 is descriptor. 2 is input from key to guest. 3 is output from guest to key. |
| 1 | 2 | Payload length. Most significant byte first. |
| 3 | Length | Descriptor bytes or one report. |
| 3 + length | 1 | XOR of all preceding bytes in this frame. Including this byte gives zero. |

A descriptor is 1 to 1024 bytes. A report is 1 to 64 bytes and must match the active descriptor. The foundation accepts only the descriptor in `include/hidlink_proto.h`. Its usage page is `0xf1d0`, its usage is 1 and both report sizes are 64. There is no report ID byte. A bad length, type, order, descriptor or check ends the reader. Remount to start a new stream in T0. Reconnect, removal and output are later work.

Mount `devh-link.so` in the running server. The module registers the descriptor it read. It provides client attach and detach callbacks. The guest client opens the server as root and attaches the input report. The host sends the report after the client signals ready. For output, the next module uses the write callback with ID 0 and type `HID_OUTPUT_REPORT` (9).

## Security key packet contract

The first packet carries a channel number, a command and a length. Up to 57 bytes fit. Each following packet carries up to 59 bytes and a sequence number from 0 to 127. The largest message is 7609 bytes. INIT on the broadcast channel allocates a channel. The caller must check the echoed nonce. The declarations in `src/fido-hid/core/ctaphid.h` define the builders and receive state. T1 supplies their implementation. [CTAP 2.1, section 11.2](https://fidoalliance.org/specs/fido-v2.1-ps-20210615/fido-client-to-authenticator-protocol-v2.1-ps-20210615.html#usb)

## Device contract for the later driver

Open `/dev/fido/0` for reading and writing. One key handles one active transaction. The driver queues requests from other opens. Use the fixed width records in `include/fido_dev.h` in native byte order. Clear reserved and padding bytes. A device control call uses the full record size.

| Operation | Contract |
| --- | --- |
| `FIDO_DCMD_INFO` | Returns version 1 of the interface, the key generation, presence, usage and report size. Generation changes on each insertion and removal. |
| `FIDO_DCMD_TRANSACTION` | Supply a channel, seven bit command, length and request bytes. INIT uses the broadcast channel and an eight byte nonce. The allocated channel is in the reply payload. Later calls use that channel. Return the reply command, length and bytes in the same record. |
| Deadline | `timeout_ms` starts at submission and includes queue time. Zero selects 30000 ms. Use a monotonic clock. A gap of 3000 ms between fragments ends assembly. Keep alive updates progress within the original deadline. |
| Status | A completed device control call returns `status` in the record. OK carries the reply. Protocol error can carry the key's one byte error in `wire_error`. Other error replies have zero length. Invalid control codes or record sizes use the system error return. |
| `FIDO_DCMD_CANCEL` | No payload. A second thread using the same open file description can cancel its queued or active transaction. Only that request ends with CANCELLED. An idle cancel succeeds. |
| `read` | Each successful read returns one `struct fido_event`. A new open first gets the current presence state. Later events report INSERT or REMOVE and the generation. An empty nonblocking read returns `EAGAIN`. Removal wakes pending transactions with REMOVED. |

T0 creates the HID collection. Package 7 D creates the device path and implements this interface.
