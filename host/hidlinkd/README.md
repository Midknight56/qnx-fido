# Host bridge

From the repo root in Ubuntu, run the host test with a local stream peer.
It needs GCC, Python 3 and the Ubuntu package `python3-cryptography`.

```bash
bash host/hidlinkd/test.sh
```

Once the local serial socket is listening, use its port below. Keep the
same software key process running from enrolment through assertion. Its
private keys and counters live in memory and are lost when it exits.

```bash
build/host/hidlinkd "$port" --softkey host/hidlinkd/softkey.py
build/host/hidlinkd "$port" --hidraw /dev/hidraw0
build/host/hidlinkd "$port" < report.bin
```

The bridge sends a heartbeat each second after the descriptor. Standard
input sends one report and exits. If the connection drops during a frame,
the bridge waits five seconds before it connects and sends a new descriptor.

With the project built and a fresh guest running with the serial link,
use these checks for idle registration and the original input path.

```bash
bash host/hidlinkd/test_idle_guest.sh "$machine"
bash tests/target/t0_skeleton.sh "$machine"
```

The raw device must use the FIDO usage and two unnumbered 64 byte reports.
The bridge adds report ID zero for writes. Reads contain the payload alone.
The terminal fixture checks the byte convention. Physical key proof is pending.
[Linux raw HID documentation](https://www.kernel.org/doc/html/v6.10/hid/hidraw.html)

## Contract for 7 E and 7 F

The software key uses the commands below over the same link as a physical key.
[FIDO Alliance protocol](https://fidoalliance.org/specs/fido-v2.1-ps-20210615/fido-client-to-authenticator-protocol-v2.1-ps-20210615.html)

| Command | Reply |
| --- | --- |
| INIT | Echoes the nonce and assigns a channel. The capability byte is `0x0c`. |
| GetInfo, `0x04` | Returns `FIDO_2_0` and ES256. |
| MakeCredential, `0x01` | Creates an ES256 credential with a 16 byte ID. Returns the public key and packed self attestation. Verify with `fido_cred_verify_self`. |
| GetAssertion, `0x02` | Requires the same relying party ID and the credential ID in the allow list. Each successful reply signs the authenticator data and fresh challenge hash. The counter starts at 1 and rises on every success. |

Use a 32 byte challenge hash. Ask for a credential that needs an allow list.
Request touch and leave PIN and user verification off for this software key.
A different credential ID returns `0x2e`.

Touch is simulated by default. Add `--touch-file PATH` to the software key
command to control touch during the same run. With a touch request and no file,
the key returns `0x27` and keeps its counter. Create the file to allow touch
again. To exercise a local check for missing touch, request an assertion with
`up=false`. The key signs a response with the touch flag cleared.
