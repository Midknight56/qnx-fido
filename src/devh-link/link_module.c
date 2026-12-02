/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "hidlink_proto.h"
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <termios.h>
#include <unistd.h>
#include <sys/io-hid.h>
#include <sys/slog.h>
#include <sys/slogcodes.h>

static int serial_fd, handle;
static bool registered;
static atomic_bool stopping;
static pthread_t reader;
static struct termios saved_mode;
static io_hid_self_t *server;
static uint8_t descriptor[sizeof hidlink_fido_descriptor];

static int client_changed(int reg, void *user)
{
    (void)reg;
    (void)user;
    return EOK;
}

static io_hid_registrant_funcs_t callbacks = {
    .nfuncs = _IO_HID_REG_NFUNCS,
    .client_attach = client_changed,
    .client_detach = client_changed
};
static hidd_device_ident_t identity = { HIDD_VENDOR_UNKNOWN, HIDD_PRODUCT_UNKNOWN, 1 };
static io_hid_registrant_t device = {
    .device_ident = &identity, .desc = descriptor, .dlen = sizeof descriptor, .funcs = &callbacks
};

static int read_exact(uint8_t *data, size_t size)
{
    struct pollfd port = { .fd = serial_fd, .events = POLLIN };
    while (size && !atomic_load(&stopping)) {
        int ready = poll(&port, 1, 100);
        if (ready == 0 || (ready < 0 && errno == EINTR))
            continue;
        if (ready < 0 || !(port.revents & POLLIN))
            return EIO;
        ssize_t count = read(serial_fd, data, size);
        if (count < 0 && (errno == EINTR || errno == EAGAIN))
            continue;
        if (count <= 0)
            return EIO;
        data += count;
        size -= (size_t)count;
    }
    return size == 0 ? EOK : ECANCELED;
}

static int receive_frame(void *module)
{
    uint8_t frame[HIDLINK_MAX_DESCRIPTOR + HIDLINK_OVERHEAD];
    int rc = read_exact(frame, HIDLINK_HEADER);
    if (rc != EOK)
        return rc;
    uint8_t type = frame[0];
    size_t size = ((size_t)frame[1] << 8) | frame[2];
    if (!hidlink_valid_size(type, size))
        return EPROTO;
    uint8_t *payload = frame + HIDLINK_HEADER;
    rc = read_exact(payload, size + 1);
    if (rc != EOK)
        return rc;
    if (hidlink_xor(frame, size + HIDLINK_OVERHEAD) != 0)
        return EPROTO;
    if (!registered) {
        if (type != HIDLINK_DESCRIPTOR || size != sizeof descriptor ||
            memcmp(payload, hidlink_fido_descriptor, size) != 0)
            return EPROTO;
        memcpy(descriptor, payload, size);
        rc = server->reg(module, &device, &handle);
        registered = rc == EOK;
        return rc;
    }
    if (type != HIDLINK_INPUT || size != HIDLINK_REPORT_BYTES)
        return EPROTO;
    void *buffer;
    rc = server->get_buffer(handle, &buffer);
    if (rc != EOK)
        return rc;
    memcpy(buffer, payload, size);
    rc = server->send_report(handle, buffer, size);
    return rc == _RESMGR_NOREPLY ? EOK : rc;
}

static void *read_link(void *module)
{
    int rc;
    do {
        rc = receive_frame(module);
    } while (rc == EOK && !atomic_load(&stopping));
    if (rc != EOK && !atomic_load(&stopping))
        slogf(_SLOG_SETCODE(_SLOGC_INPUT, 0), _SLOG_ERROR, "Keygate link stopped: %d", rc);
    return NULL;
}

static int link_init(void *module, dispatch_t *dispatch, io_hid_self_t *ioh, char *options)
{
    (void)dispatch;
    (void)options;
    serial_fd = open("/dev/ser2", O_RDWR | O_NOCTTY | O_NONBLOCK);
    if (serial_fd == -1)
        return errno;
    if (tcgetattr(serial_fd, &saved_mode) == -1) {
        int rc = errno;
        close(serial_fd);
        return rc;
    }
    struct termios mode = saved_mode;
    cfmakeraw(&mode);
    mode.c_cflag |= CLOCAL | CREAD;
    cfsetispeed(&mode, B115200);
    cfsetospeed(&mode, B115200);
    int rc = EOK;
    if (tcsetattr(serial_fd, TCSAFLUSH, &mode) == -1) {
        rc = errno;
    } else {
        atomic_store(&stopping, false);
        registered = false;
        server = ioh;
        rc = pthread_create(&reader, NULL, read_link, module);
        if (rc != EOK)
            tcsetattr(serial_fd, TCSANOW, &saved_mode);
    }
    if (rc != EOK)
        close(serial_fd);
    return rc;
}

static int link_shutdown(void *module)
{
    (void)module;
    atomic_store(&stopping, true);
    int rc = pthread_join(reader, NULL);
    if (rc != EOK)
        return rc;
    if (registered) {
        rc = server->dereg(handle);
        if (rc == ENODEV)
            rc = EOK;
    }
    tcsetattr(serial_fd, TCSANOW, &saved_mode);
    close(serial_fd);
    return rc;
}

io_hid_dll_entry_t io_hid_dll_entry = {
    .name = "devh-link", .nfuncs = 2, .init = link_init, .shutdown = link_shutdown
};
