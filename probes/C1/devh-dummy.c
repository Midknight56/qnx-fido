#include <errno.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <sys/hidut.h>
#include <sys/io-hid.h>
#include <sys/slog.h>
#include <sys/slogcodes.h>

enum { REPORT_BYTES = 64 };
#define LOG_CODE _SLOG_SETCODE(_SLOGC_INPUT, 0)

static uint8_t descriptor[] = {
    0x06, 0xD0, 0xF1,   /* FIDO usage page */
    0x09, 0x01,         /* Authenticator device */
    0xA1, 0x01,         /* Application collection */
    0x09, 0x20,         /* Input report data */
    0x15, 0x00,         /* Logical minimum */
    0x26, 0xFF, 0x00,   /* Logical maximum */
    0x75, 0x08,         /* Bits per item */
    0x95, REPORT_BYTES,
    0x81, 0x02,         /* Input, data, variable, absolute */
    0x09, 0x21,         /* Output report data */
    0x95, REPORT_BYTES,
    0x91, 0x02,         /* Output, data, variable, absolute */
    0xC0
};

static io_hid_self_t *server;
static int device_handle;
static pthread_t sender;
static atomic_bool stopping;
static hidd_device_ident_t identity = { HIDD_VENDOR_UNKNOWN, HIDD_PRODUCT_UNKNOWN, 0x0001 };

static int client_changed(int handle, void *user)
{
    (void)handle;
    (void)user;
    return EOK;
}

static int write_report(int handle, void *user, uint8_t id, uint16_t type,
                        void *data, uint16_t len)
{
    (void)handle;
    (void)user;
    if (id != 0 || type != HID_OUTPUT_REPORT || len != REPORT_BYTES) {
        slogf(LOG_CODE, _SLOG_ERROR, "fido_c1: rejected output id=%u type=%u len=%u", id, type, len);
        return EINVAL;
    }

    char hex[2 * REPORT_BYTES + 1];
    const uint8_t *bytes = data;
    for (unsigned i = 0; i < len; ++i)
        snprintf(hex + 2 * i, 3, "%02x", bytes[i]);
    return slogf(LOG_CODE, _SLOG_INFO, "fido_c1: Output id=%u type=%u len=%u data=%s",
                 id, type, len, hex) == -1 ? errno : EOK;
}

static io_hid_registrant_funcs_t callbacks = {
    .nfuncs = _IO_HID_REG_NFUNCS,
    .client_attach = client_changed,
    .client_detach = client_changed,
    .report_write = write_report
};

static io_hid_registrant_t device = {
    .device_ident = &identity,
    .desc = descriptor,
    .dlen = sizeof(descriptor),
    .funcs = &callbacks
};

static void *send_inputs(void *unused)
{
    (void)unused;
    uint8_t counter = 0;
    while (!atomic_load(&stopping)) {
        struct timespec remaining = { .tv_sec = 1 };
        while (nanosleep(&remaining, &remaining) == -1 && errno == EINTR)
            continue;
        if (atomic_load(&stopping))
            break;

        void *buffer;
        int rc = server->get_buffer(device_handle, &buffer);
        if (rc == EOK) {
            memset(buffer, 0, REPORT_BYTES);
            ((uint8_t *)buffer)[0] = counter++;
            rc = server->send_report(device_handle, buffer, REPORT_BYTES);
        }
        if (rc == ENODEV)
            break;
        /* A pending client can receive the report directly through the server. */
        if (rc != EOK && rc != _RESMGR_NOREPLY)
            slogf(LOG_CODE, _SLOG_ERROR, "fido_c1: input send: %s (%d)", strerror(rc), rc);
    }
    return NULL;
}

static int init(void *dll_handle, dispatch_t *dispatch, io_hid_self_t *ioh, char *options)
{
    (void)dispatch;
    (void)options;
    server = ioh;
    atomic_store(&stopping, false);
    int rc = server->reg(dll_handle, &device, &device_handle);
    if (rc != EOK) {
        slogf(LOG_CODE, _SLOG_ERROR, "fido_c1: registration: %s (%d)", strerror(rc), rc);
        return rc;
    }

    rc = pthread_create(&sender, NULL, send_inputs, NULL);
    if (rc != EOK) {
        server->dereg(device_handle);
        slogf(LOG_CODE, _SLOG_ERROR, "fido_c1: sender: %s (%d)", strerror(rc), rc);
        return rc;
    }
    slogf(LOG_CODE, _SLOG_INFO, "fido_c1: registered one device");
    return EOK;
}

static int shutdown(void *dll_handle)
{
    (void)dll_handle;
    atomic_store(&stopping, true);
    int rc = pthread_join(sender, NULL);
    if (rc != EOK)
        return rc;
    rc = server->dereg(device_handle);
    /* The unmount path removes registered devices before calling shutdown. */
    if (rc == ENODEV)
        rc = EOK;
    slogf(LOG_CODE, _SLOG_INFO, "fido_c1: device removal returned %d", rc);
    return rc;
}

io_hid_dll_entry_t io_hid_dll_entry = {
    .name = "devh-dummy",
    .nfuncs = 2,
    .init = init,
    .shutdown = shutdown
};
