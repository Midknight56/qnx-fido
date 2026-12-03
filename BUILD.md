# Build Keygate 0.1.0

Run the commands in Bash on Ubuntu 24.04. The guest uses the QNX 8.0 Quick Start image 0.5.0 for x86_64. Use QNX SDP 8.0 and the `qcc` toolchain with target `gcc_ntox86_64`. Install the kit at `~/qnx800` and use the stock QEMU 8.2.2 package.

The host needs the following packages.

```text
qemu-system-x86 gcc make git cmake ninja-build pkg-config python3 python3-cryptography openssh-client sshpass
```

The account running the demo needs access to `/dev/kvm`. Put the Quick Start output with `disk-qemu` and `ifs.bin` in `~/qsti/qemu/output`, or set `KEYGATE_IMAGE` to that folder. Keep the stock guest account for this local demo. By default the launcher uses ports 2222 and 2225. Both listen only on the host. Set `SSH_PORT` and `LINK_PORT` if those ports are in use.

## Run the judge path

From the project checkout, run this command.

```bash
bash evidence/7-I/judge-path.sh
```

The script clones the current commit into a new temporary folder. It sources the kit environment and runs the [project build](scripts/build.sh). The [library build](src/libfido2-qnx/build.sh) fetches pinned libfido2 and libcbor sources with the [fetch script](scripts/fetch-upstream.sh). Their source and build folders stay outside the checkout. The script builds Keygate and a key presence check with `qcc`.

The [launcher](scripts/run-qemu.sh) starts a fresh guest disk snapshot with no window. The first serial port is the console. The second goes to `/dev/ser2` in the guest and a local socket on the host. The bridge opens that socket with the software key. The rig needs no USB setup.

The script copies the module and programs into a guest test folder. It starts the driver, waits for `/dev/fido/0` and mounts the module into the running HID server. It starts the first software key and checks that it is present. It then runs `keygate enroll` and `keygate verify` in the first store. Look for `VERIFIED` and the credential identity. This is the successful unlock check.

The script stops the first key and waits for its removal. It starts another software key and enrols that key in a separate store. It then tries the original store with this key. Look for `Refused: key did not answer` and a refusal with exit 1.

The script then stops the bridge and that guest. It starts a second fresh guest with the project machine runner (see Test machines below) and runs the [session check](src/session/t6.sh) there, with the libraries it built. Look for these lines in this order.

```text
PASS judge path: clock request refused before unlock
PASS judge path: clock request allowed inside the verified session
PASS judge path: session expired, service tool gone and the next clock request refused
PASS judge path: audit log matches every attempt
```

This part needs the Test machines packages. The second guest is named `keygate-judge-session` unless `QVM_SESSION_MACHINE` names another free one. The script stops every guest before it exits.

To use the project machine runner (see Test machines below) instead, set `QVM_MACHINE` to a free name before the same command. This uses the stock QEMU binary, a fresh disk overlay and a second serial port. The lab runner picks the ports.

```bash
QVM_MACHINE=keygate-judge bash evidence/7-I/judge-path.sh
```

The [saved run](evidence/7-I/judge-path.txt) shows the commands and results, both parts on fresh named machines. The [earlier run](evidence/7-I/judge-path-765bfe1.txt) covers only the key part.

## Run the project checks

Build first, then run the gate with a name for its machines. It starts a fresh test machine for each guest check and stops it after. See the [gate](scripts/gate.sh) for the checks.

```bash
source ~/qnx800/qnxsdp-env.sh
bash scripts/build.sh
bash scripts/gate.sh keygate
```

## Test machines

The project checks start named QNX test machines with [tools/qvm](tools/qvm). It is part of this project, so a fresh clone needs nothing else. Scripts call this copy, not one installed on the system. It needs no root and no systemd. It uses KVM when it can and runs without it when it cannot.

Install these packages.

```bash
sudo apt install qemu-system-x86 qemu-utils sshpass python3-pil
```

Set `QVM_IMG` to the quick start image output folder. That folder holds `ifs.bin` and `disk-qemu`. The default is `~/qsti/qemu/output`.

```bash
export QVM_IMG=~/qsti/qemu/output
tools/qvm up demo --serial-link
tools/qvm list
tools/qvm down demo
```

Machine files go to `~/qvm`. Set `QVM_STATE` to use another folder.