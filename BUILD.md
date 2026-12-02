# Build Keygate 0.1.0

Use Ubuntu 24.04 in WSL with the QNX SDP 8.0 kit. The guest is the x86_64 QNX 8.0 Quick Start image. Run these commands in Bash from the checkout. The host build uses gcc. The guest build uses `qcc -Vgcc_ntox86_64`.

```bash
source ~/qnx800/qnxsdp-env.sh
bash scripts/build.sh
make -C tests/host test
```

The sender and host test are in `build/host/`. The module, guest client and contract test are in `build/x86_64/`. These folders are local build output.

## Named test machine

Use an unused machine name. The runner boots a fresh guest disk on each start. The socket for the second serial port listens on the local host. The test looks up its port, copies the two guest files into `/tmp`, mounts the module, runs the client with root rights and unmounts the module. The guest's normal input server stays running.

```bash
machine=keygate-t0
qvm up "$machine" --serial-link || exit 1
trap 'qvm down "$machine"' EXIT
bash tests/target/t0_skeleton.sh "$machine"
bash scripts/gate.sh "$machine"
```

T0 prints the sent and received bytes and checks all 64. The gate runs T0 again and lists T1 through T7. Its exit code is 1 while any planned row is red. To copy only the guest files, run `bash scripts/deploy.sh "$machine"`.

## Stock emulator

The standalone launcher needs the raw disk and `ifs.bin` in the image output folder. It uses a temporary disk snapshot and opens no window. Its first serial port is the console. Its second is the link. The default SSH port is 2222 and the link port is 2225. Set `SSH_PORT` and `LINK_PORT` to choose other local ports.

```bash
bash scripts/run-qemu.sh "$HOME/qsti/qemu/output"
```

From a second terminal, copy `build/x86_64/devh-link.so` and `build/x86_64/skeleton_client` to the guest's `/tmp` with `scp -P 2222` and the guest account `qnxuser@127.0.0.1`. In the guest run `sudo mount -T io-hid /tmp/devh-link.so`, then `sudo /tmp/skeleton_client`. Start `build/host/hidlinkd 2225` on the host with a pipe as its input. It sends the descriptor immediately. Write 64 binary bytes to the pipe once the client prints READY. Unmount with `sudo umount /dev/io-hid/devh-link.so`. Stop the emulator from its console. The automated T0 command above uses the named machine runner.

## Upstream libraries

The foundation build needs no upstream checkout. To prepare the two sources for package 7 E, run the command below. It fetches libcbor at tag `v0.15.0` and libfido2 at tag `1.17.0`. It checks the revisions from C4. The destination must be outside this checkout.

```bash
bash scripts/fetch-upstream.sh "$HOME/.cache/keygate/upstream"
```
