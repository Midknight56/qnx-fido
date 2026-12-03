/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */

io_hid_dll_entry_t io_hid_dll_entry = {
    .name = "devh-link", .nfuncs = 2, .init = link_init, .shutdown = link_shutdown
};

static io_hid_registrant_funcs_t callbacks = {
    .nfuncs = _IO_HID_REG_NFUNCS,
    .client_attach = client_changed,
    .client_detach = client_changed,
    .report_write = write_report
};
static hidd_device_ident_t identity = { HIDD_VENDOR_UNKNOWN, HIDD_PRODUCT_UNKNOWN, 1 };
static io_hid_registrant_t device = {
    .device_ident = &identity, .desc = descriptor, .dlen = sizeof descriptor, .funcs = &callbacks
};

static int register_device(void *module, const uint8_t *payload)
{
    memcpy(descriptor, payload, sizeof descriptor);
    set_writable(true);
    int rc = server->reg(module, &device, &handle);
    registered = rc == EOK;
    if (!registered)
        set_writable(false);
    return rc;
}

static int send_input(const uint8_t *payload)
{
    void *buffer;
    int rc = server->get_buffer(handle, &buffer);
    if (rc != EOK)
        return rc;
    memcpy(buffer, payload, HIDLINK_REPORT_BYTES);
    rc = server->send_report(handle, buffer, HIDLINK_REPORT_BYTES);
    return rc == _RESMGR_NOREPLY ? EOK : rc;
}
