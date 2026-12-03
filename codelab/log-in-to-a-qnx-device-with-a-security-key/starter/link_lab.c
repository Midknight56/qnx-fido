/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */

/* Step 1: Add the module entry here. */

static io_hid_registrant_funcs_t callbacks = {
    .nfuncs = _IO_HID_REG_NFUNCS,
    /* Step 2: Add client attach and detach. */
    /* Step 3: Add the output report callback. */
};
static hidd_device_ident_t identity = { HIDD_VENDOR_UNKNOWN, HIDD_PRODUCT_UNKNOWN, 1 };
static io_hid_registrant_t device = {
    .device_ident = &identity, .desc = descriptor, .dlen = sizeof descriptor, .funcs = &callbacks
};

static int register_device(void *module, const uint8_t *payload)
{
    /* Step 2: Copy the descriptor and register the device. */
}

static int send_input(const uint8_t *payload)
{
    /* Step 3: Fill a server buffer and send the input report. */
}
