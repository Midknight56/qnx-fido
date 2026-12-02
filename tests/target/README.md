Tests that run on the QNX guest.

## T7 fault and load checks

T7 verifies refused assertions, overlapping requests, a silent key, removal and
reconnection. Two clients then check the bytes in 100000 replies. The software
key also checks every request in order for each client.

Run from the checkout in WSL. Build the library with
`bash src/libfido2-qnx/build.sh` from a checkout with Unix line endings.
Use a fresh machine name. The recorded load run used this guest setup.

```bash
machine=keygate-t7
qvm up "$machine" --serial-link -- -set chardev.link.nodelay=on -global isa-serial.baudbase=1843200 || exit 1
trap 'qvm down "$machine"' EXIT
bash tests/target/t7.sh "$machine"
```
