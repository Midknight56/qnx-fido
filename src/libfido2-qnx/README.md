# Security key library on QNX

Build from the checkout in Ubuntu. The build uses the revisions from C4
and writes the sources and binaries to a folder outside the checkout.
Pass an absolute build folder as the first argument to override the default.

```bash
source ~/qnx800/qnxsdp-env.sh
bash src/libfido2-qnx/build.sh
```

The default install folder is `$HOME/.cache/keygate/7-E/install`.
It contains the headers, both static libraries and `bin/keygate-info`.
Link clients with `libfido2.a` followed by `libcbor.a`, then the
kit libraries `libcrypto.so.3` and `libz.a`.

On the guest, call `fido_dev_open` with `/dev/fido/0`.
The driver sends each request and collects its reply in one call.
Use one caller per open handle. A second thread can call `fido_dev_cancel`.
Open the device again after key removal. The program prints each version
returned by the key.

For T4, use an active test machine with the serial link option.

```bash
bash src/libfido2-qnx/t4.sh "$machine"
```

T4 first opens the path with no key attached and expects a library error.
It then connects the software key, reads its protocol versions, and prints the
64 byte reports at the key. Open sends INIT and a GetInfo request. The program
then asks for GetInfo again to list the versions. An optional second argument
selects a different library install folder.
