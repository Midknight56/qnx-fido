summary: Build the Keygate link module and ask a software key for its version.
id: log-in-to-a-qnx-device-with-a-security-key
categories: qnx
status: Published

# Build the Keygate link module

## Copy the starter
Duration: 3:00

You will write 40 lines of C that let Keygate find a security key and talk to it. The key is a program on your computer. You need no physical key.

Use the kit, guest image and host packages in the [build guide](../../BUILD.md). The guest is a test machine. Run these commands in Bash from the project root. Open `link_lab.c` in the lab directory and leave the starter copy as it is.

```bash
lab=codelab/log-in-to-a-qnx-device-with-a-security-key
cp -i "$lab/starter/link_lab.c" "$lab/link_lab.c"
bash codelab/check.sh "$lab/link_lab.c"
```

```text
FAIL: Module entry. Fill in this section of link_lab.c.
FAIL: Device attach. Fill in this section of link_lab.c.
FAIL: Report path. Fill in this section of link_lab.c.
```

The check joins your code to the [serial support](../../src/devh-link/link_module.c) from Keygate. The support opens the second serial port, reads frames and handles link loss. You write the part that connects it to `io-hid`, the server for human interface devices (HID).

## 1. Give the server a module entry
Duration: 3:00

Replace the Step 1 comment with this table. The server calls `link_init` to open the serial port and start the reader. It calls `link_shutdown` to stop the reader, remove the device and close the port.

```c
io_hid_dll_entry_t io_hid_dll_entry = {
    .name = "devh-link", .nfuncs = 2, .init = link_init, .shutdown = link_shutdown
};
```

Run `bash codelab/check.sh "$lab/link_lab.c"` again. Expect `PASS: Module entry.` The other two steps still need code.

## 2. Attach the device
Duration: 5:00

Replace the Step 2 comment in `callbacks` with these two lines. They let clients attach to the key and detach from it. The support supplies `client_changed`.

```c
    .client_attach = client_changed,
    .client_detach = client_changed,
```

Replace the Step 2 comment inside `register_device` with these lines. The descriptor is the byte list that describes the key. The [link header](../../include/hidlink_proto.h) sets usage page `0xF1D0`, the code for FIDO security keys, and gives the key one 64 byte report in each direction. A report is a block of data sent to or from a device.

```c
    memcpy(descriptor, payload, sizeof descriptor);
    set_writable(true);
    int rc = server->reg(module, &device, &handle);
    registered = rc == EOK;
    if (!registered)
        set_writable(false);
    return rc;
```

`reg` adds the device and gives back a handle, the number that identifies it. A client can write as soon as the device is visible, so enable writes before `reg`. Turn them off if `reg` returns an error. The support calls `dereg` when the key leaves.

Run the same check. Expect `PASS: Module entry.` and `PASS: Device attach.` The report path still needs code.

## 3. Pass reports in both directions
Duration: 5:00

Replace the Step 3 comment in `callbacks` with this line. The support's `write_report` accepts a 64 byte output report and sends it over the serial port to the key.

```c
    .report_write = write_report
```

Replace the Step 3 comment inside `send_input` with these lines. This code handles the reply from the key. Ask the server for space, copy the report and send it with the same device handle. Treat `_RESMGR_NOREPLY` as success, just as the main module does.

```c
    void *buffer;
    int rc = server->get_buffer(handle, &buffer);
    if (rc != EOK)
        return rc;
    memcpy(buffer, payload, HIDLINK_REPORT_BYTES);
    rc = server->send_report(handle, buffer, HIDLINK_REPORT_BYTES);
    return rc == _RESMGR_NOREPLY ? EOK : rc;
```

Build your module with `qcc`, the compiler for the guest. The check loads the kit from `~/qnx800` if needed.

```bash
bash codelab/check.sh "$lab/link_lab.c"
```

```text
PASS: Module entry.
PASS: Device attach.
PASS: Report path.
PASS: The reader module compiled.
Guest check: run later.
```

Compare your code with the [solution](solution/link_lab.c) if a step is missing.

## 4. See the device and read the key version
Duration: 4:00

Use a free guest name. Change `1` at the end if that name is in use. This run builds your module again and starts a fresh guest. It stops the guest when done.

```bash
bash codelab/check.sh --guest qnx-fido-g1-1 "$lab/link_lab.c"
```

After the compile checks, look for these lines.

```text
PASS: Lab support programs compiled.
PASS: Fresh guest ready.
PASS: Lab files copied.
PASS: /dev/fido/0 appeared.
PASS: Reader module loaded.
PASS: Software key attached.
PASS: Software key replied with version 0.1.0.
PASS: Fresh guest stopped.
```

The device driver creates `/dev/fido/0`. The bridge carries data between the guest and the software key. The check waits until the key attaches, then sends one `INIT` request through that path. The request starts a key channel and asks for the version. The check reads the reply and checks the version and the eight bytes echoed from the request.
