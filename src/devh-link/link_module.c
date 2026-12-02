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
#include <time.h>
#include <unistd.h>
#include <sys/hidut.h>
#include <sys/io-hid.h>
#include <sys/slog.h>
#include <sys/slogcodes.h>

enum { LINK_HEARTBEAT = 4, LINK_LEASE_MS = 5000, LINK_WRITE_MS = 1000 };

static int serial_fd, handle;
static bool registered;
static bool writable;
static atomic_bool stopping, write_failed;
static pthread_mutex_t output_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_t reader;
static struct termios saved_mode;
static io_hid_self_t *server;
static uint8_t descriptor[sizeof hidlink_fido_descriptor];
static uint8_t announcement[sizeof descriptor + HIDLINK_OVERHEAD];

struct input_state {
    uint8_t frame[HIDLINK_REPORT_BYTES + HIDLINK_OVERHEAD];
    size_t used, total, matched;
    uint64_t last_seen;
};

static uint64_t monotonic_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000 + (uint64_t)now.tv_nsec / 1000000;
}

static int client_changed(int reg, void *user)
{
    (void)reg;
    (void)user;
    return EOK;
}

static int write_frame(const uint8_t *frame, size_t size)
{
    uint64_t until = monotonic_ms() + LINK_WRITE_MS;
    while (size && !atomic_load(&stopping)) {
        uint64_t now = monotonic_ms();
        if (now >= until)
            return ETIMEDOUT;
        ssize_t count = write(serial_fd, frame, size);
        if (count > 0) {
            frame += count;
            size -= (size_t)count;
            continue;
        }
        if (count == 0)
            return EIO;
        if (errno == EINTR)
            continue;
        if (errno != EAGAIN && errno != EWOULDBLOCK)
            return errno;
        struct pollfd port = { .fd = serial_fd, .events = POLLOUT };
        int rc = poll(&port, 1, (int)(until - now));
        if (rc > 0 && (port.revents & (POLLERR | POLLHUP | POLLNVAL)))
            return EIO;
        if (rc < 0 && errno != EINTR)
            return errno;
    }
    return size == 0 ? EOK : ECANCELED;
}

static int write_report(int reg, void *user, uint8_t id, uint16_t type, void *data, uint16_t size)
{
    (void)reg;
    (void)user;
    if (id != 0 || type != HID_OUTPUT_REPORT || size != HIDLINK_REPORT_BYTES || !data)
        return EINVAL;

    uint8_t frame[HIDLINK_REPORT_BYTES + HIDLINK_OVERHEAD];
    size_t length = hidlink_encode(frame, sizeof frame, HIDLINK_OUTPUT, data, size);
    pthread_mutex_lock(&output_lock);
    int rc = ENODEV;
    if (writable && !atomic_load(&stopping)) {
        rc = write_frame(frame, length);
        if (rc != EOK) {
            writable = false;
            atomic_store(&write_failed, true);
        }
    }
    pthread_mutex_unlock(&output_lock);
    return rc;
}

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

static void set_writable(bool ready)
{
    pthread_mutex_lock(&output_lock);
    writable = ready;
    atomic_store(&write_failed, false);
    pthread_mutex_unlock(&output_lock);
}

static int remove_device(void)
{
    set_writable(false);
    if (!registered)
        return EOK;
    int rc = server->dereg(handle);
    if (rc != EOK && rc != ENODEV)
        return rc;
    registered = false;
    return EOK;
}

static int register_device(void *module, const uint8_t *payload)
{
    memcpy(descriptor, payload, sizeof descriptor);
    /* A client can attach and write as soon as registration is visible. */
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

static int reset_input(struct input_state *input)
{
    input->used = 0;
    input->matched = 0;
    return remove_device();
}

static int read_byte(struct input_state *input, void *module, uint8_t byte)
{
    if (!registered) {
        if (byte == announcement[input->matched])
            ++input->matched;
        else
            /* The first two descriptor frame bytes occur only at its start. */
            input->matched = byte == announcement[0];
        if (input->matched != sizeof announcement)
            return EOK;
        input->matched = 0;
        input->last_seen = monotonic_ms();
        return register_device(module, announcement + HIDLINK_HEADER);
    }

    uint8_t *frame = input->frame;
    frame[input->used++] = byte;
    uint8_t type = frame[0];
    if (input->used < HIDLINK_HEADER)
        return EOK;
    if (input->used == HIDLINK_HEADER) {
        size_t size = ((size_t)frame[1] << 8) | frame[2];
        if (!((type == HIDLINK_INPUT && size == HIDLINK_REPORT_BYTES) ||
              (type == HIDLINK_DESCRIPTOR && size == sizeof descriptor) ||
              (type == LINK_HEARTBEAT && size == 0)))
            return reset_input(input);
        input->total = size + HIDLINK_OVERHEAD;
    }
    if (input->used < input->total)
        return EOK;
    if (hidlink_xor(frame, input->total) != 0)
        return reset_input(input);

    input->used = 0;
    input->last_seen = monotonic_ms();
    if (type == LINK_HEARTBEAT)
        return EOK;
    if (type == HIDLINK_INPUT)
        return send_input(frame + HIDLINK_HEADER);

    /* A new descriptor at a frame boundary starts a fresh device session. */
    int rc = remove_device();
    if (rc != EOK || memcmp(frame, announcement, sizeof announcement) != 0)
        return rc;
    return register_device(module, frame + HIDLINK_HEADER);
}

static void *read_link(void *module)
{
    struct pollfd port = { .fd = serial_fd, .events = POLLIN };
    struct input_state input = {0};
    int rc = EOK;
    while (rc == EOK && !atomic_load(&stopping)) {
        int ready = poll(&port, 1, 100);
        if (atomic_load(&stopping))
            break;
        /* The serial port stays open when the host socket drops. */
        if (registered && (atomic_load(&write_failed) ||
                           monotonic_ms() - input.last_seen >= LINK_LEASE_MS))
            rc = reset_input(&input);
        if (rc != EOK)
            break;
        if (ready == 0 || (ready < 0 && errno == EINTR))
            continue;
        if (ready < 0 || !(port.revents & POLLIN)) {
            rc = EIO;
            break;
        }
        uint8_t bytes[256];
        ssize_t count = read(serial_fd, bytes, sizeof bytes);
        if (count < 0 && (errno == EINTR || errno == EAGAIN))
            continue;
        if (count <= 0) {
            rc = EIO;
            break;
        }
        for (ssize_t i = 0; i < count && rc == EOK && !atomic_load(&stopping); ++i)
            rc = read_byte(&input, module, bytes[i]);
    }
    if (!atomic_load(&stopping)) {
        remove_device();
        slogf(_SLOG_SETCODE(_SLOGC_INPUT, 0), _SLOG_ERROR, "Keygate link stopped: %d", rc);
    }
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
        hidlink_encode(announcement, sizeof announcement, HIDLINK_DESCRIPTOR,
                       hidlink_fido_descriptor, sizeof descriptor);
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
    rc = remove_device();
    tcsetattr(serial_fd, TCSANOW, &saved_mode);
    close(serial_fd);
    return rc;
}

io_hid_dll_entry_t io_hid_dll_entry = {
    .name = "devh-link", .nfuncs = 2, .init = link_init, .shutdown = link_shutdown
};
