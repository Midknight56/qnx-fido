# Guest device

The driver serves `/dev/fido/0` for the first key with FIDO usage and
64 byte input and output reports. Run it as root in the guest. Open the
device for reading and writing to submit or cancel requests.

Each open can submit one request at a time. Requests from other opens wait in
order. The deadline includes that wait. A separate open cannot cancel the
request. A duplicate of the same open can. After an interrupted exchange, the
driver uses INIT to bring the key back in sync before sending another request.

T3 builds the driver and test client. It mounts the link module, connects the
software key, runs the checks and removes the files it placed on the guest.
Run it from the repo root on a guest started with the serial link option.

```bash
bash src/fido-hid/qnx/t3.sh "$machine"
```

To build just the guest driver, load the kit and use this command from the
repo root.

```bash
source ~/qnx800/qnxsdp-env.sh
mkdir -p build/x86_64
qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -Iinclude -Isrc/fido-hid/core \
    src/fido-hid/qnx/fido_hid.c src/fido-hid/core/ctaphid.c -lhiddi -o build/x86_64/fido-hid
```
