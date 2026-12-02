summary: Register a FIDO security key in the QNX HID server and pass reports in both directions.
id: log-in-to-a-qnx-device-with-a-security-key
categories: qnx
status: Published

# Log in to a QNX device with a security key

## What you will build
Duration: 2:00

A small module for `io-hid`, the QNX server for Human Interface Devices (HID). The module presents a software key as a FIDO device. FIDO is the security key protocol family. The key sends reports over the second serial port. The driver and verifier use those reports to check a key locally.

Set up the kit, image and host packages in the [build guide](../../BUILD.md). Work from the repo root in Bash.

## Describe the reports
Duration: 4:00

Open [the link header](../../include/hidlink_proto.h) and find `hidlink_fido_descriptor`.

```bash
grep -n hidlink_fido_descriptor include/hidlink_proto.h
```

Start the descriptor with the bytes `0x06, 0xd0, 0xf1`. They set the usage page, which groups related device functions, to `0xF1D0`. The next bytes, `0x09, 0x01`, select the FIDO key usage. Start an application collection with `0xa1, 0x01`. Declare two 64 byte reports, one input and one output. Each field is eight bits. There is no report ID item. End the collection with `0xc0`.

Use the complete descriptor in the header as the byte list for your module. The input usage is `0x20` and the output usage is `0x21`. Keep their sizes in sync with the reports you pass.

## Register the device
Duration: 6:00

Open the [module](../../src/devh-link/link_module.c). Find the entry point, callback table and device registration.

```bash
grep -n -e io_hid_dll_entry -e register_device -e io_hid_registrant_funcs_t src/devh-link/link_module.c
```

Include the kit's `sys/io-hid.h` in your module. Export `io_hid_dll_entry` with the module name and callbacks for startup and shutdown. At startup save the server pointer. Open the stream and read the descriptor before you present the device to clients.

Use an `io_hid_registrant_t` with the device identity, descriptor, descriptor length and function table. Keep that data alive for the whole registration. Set the client attach and detach callbacks. Add a write callback for client output. In this example the caller supplies the module token and the server returns a handle for later reports.

```c
int rc = server->reg(module, &device, &handle);
registered = rc == EOK;
```

When the key leaves, stop accepting writes and call `server->dereg(handle)`. On shutdown the example also stops its reader and closes the stream.

## Pass an input report and an output report
Duration: 6:00

```bash
grep -n -e get_buffer -e send_report -e HID_OUTPUT_REPORT src/devh-link/link_module.c
```

For input, check that the stream frame holds one complete 64 byte report. Ask the server for a buffer with `get_buffer`. After success, copy the 64 bytes into it and call `send_report` with the same handle. See `send_input` for how the module handles return values.

For output, accept ID 0, type `HID_OUTPUT_REPORT` and exactly 64 bytes. Add the link header and check byte with `hidlink_encode`. Write the full frame to the stream. The example takes a lock so a write cannot race with device removal. Its reader also handles partial frames and drops the registration on link loss.

## Build and see the reports reach the verifier
Duration: 5:00

Use the [judge script](../../evidence/7-I/judge-path.sh) to build from a clean copy of the current commit. The script compiles the module with `qcc` and mounts it into the guest HID server. The driver waits for the registered key and the verifier sends its requests through the driver.

```bash
QVM_MACHINE=l3-sol-c-7 bash evidence/7-I/judge-path.sh
```

The command above uses a lab with the named machine runner. Use the stock launcher command in the [build guide](../../BUILD.md) if your lab lacks that runner.

Look for the first key to enrol and produce `VERIFIED`. The script then enrols a second key in its own store and proves that it cannot unlock the first store. Both flows exchange input and output reports. The [saved run](../../evidence/7-I/judge-path.txt) gives the expected results.
