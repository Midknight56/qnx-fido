/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "fido_dev.h"
#include "fido.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <unistd.h>

struct qnx_device {
    int fd;
    uint32_t generation;
    bool reply_ready;
    struct fido_transaction reply;
};

static int device_info(int fd, struct fido_info *info)
{
    *info = (struct fido_info){0};
    int rc = devctl(fd, FIDO_DCMD_INFO, info, sizeof *info, NULL);
    if (rc != 0) {
        fido_log_error(rc, "%s: device info", __func__);
        return -1;
    }
    if (info->abi_version != FIDO_ABI_VERSION || info->present != 1 ||
        info->usage_page != 0xf1d0 || info->usage != 1 ||
        info->report_bytes != CTAP_MAX_REPORT_LEN) {
        fido_log_debug("%s: missing or incompatible key", __func__);
        return -1;
    }
    return 0;
}

void *fido_hid_open(const char *path)
{
    struct fido_info info;
    struct qnx_device *device;

    int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0)
        return NULL;
    if (device_info(fd, &info) != 0 || (device = calloc(1, sizeof *device)) == NULL) {
        close(fd);
        return NULL;
    }
    device->fd = fd;
    device->generation = info.generation;
    return device;
}

void fido_hid_close(void *handle)
{
    struct qnx_device *device = handle;
    close(device->fd);
    freezero(device, sizeof *device);
}

int fido_qnx_tx(fido_dev_t *dev, uint8_t command, const void *data, size_t length, int *ms)
{
    struct qnx_device *device = dev->io_handle;
    struct fido_info info;
    struct timespec start;

    if (device == NULL || length > FIDO_MAX_PAYLOAD || (length && data == NULL))
        return -1;
    if (command == CTAP_CMD_CANCEL) {
        /* Cancel may run on a second thread while a transaction is waiting. */
        return devctl(device->fd, FIDO_DCMD_CANCEL, NULL, 0, NULL) == 0 ? 0 : -1;
    }

    device->reply_ready = false;
    struct fido_transaction *reply = &device->reply;
    explicit_bzero(reply, sizeof *reply);
    if (*ms == 0 || fido_time_now(&start) != 0 ||
        device_info(device->fd, &info) != 0 || info.generation != device->generation ||
        fido_time_delta(&start, ms) != 0 || *ms == 0 || fido_time_now(&start) != 0)
        return -1;

    /* libfido2 stores channel bytes as received. The device takes a host integer. */
    uint32_t cid = ntohl(dev->cid);
    reply->cid = cid;
    reply->command = command;
    reply->timeout_ms = *ms < 0 ? 0 : (uint32_t)*ms;
    reply->length = (uint16_t)length;
    if (length)
        memcpy(reply->data, data, length);

    /* The driver runs the whole exchange. RX consumes the saved reply once. */
    int rc = devctl(device->fd, FIDO_DCMD_TRANSACTION, reply, sizeof *reply, NULL);
    if (fido_time_delta(&start, ms) != 0 || rc != 0) {
        if (rc != 0)
            fido_log_error(rc, "%s: transaction", __func__);
        explicit_bzero(reply, sizeof *reply);
        return -1;
    }
    if (reply->cid != cid || device_info(device->fd, &info) != 0 ||
        info.generation != device->generation) {
        explicit_bzero(reply, sizeof *reply);
        return -1;
    }
    device->reply_ready = true;
    return 0;
}

int fido_qnx_rx(fido_dev_t *dev, uint8_t command, void *data, size_t capacity)
{
    struct qnx_device *device = dev->io_handle;
    if (device == NULL || !device->reply_ready)
        return -1;

    device->reply_ready = false;
    struct fido_transaction *reply = &device->reply;
    int length = -1;
    if (reply->status == FIDO_OK && reply->command == command &&
        reply->length <= sizeof reply->data && reply->length <= capacity &&
        (!reply->length || data != NULL)) {
        length = reply->length;
        if (length)
            memcpy(data, reply->data, (size_t)length);
    } else {
        fido_log_debug("%s: driver status %u, key error 0x%02x", __func__,
            (unsigned)reply->status, (unsigned)reply->wire_error);
    }
    explicit_bzero(reply, sizeof *reply);
    return length;
}

size_t fido_hid_report_in_len(void *handle)
{
    (void)handle;
    return CTAP_MAX_REPORT_LEN;
}

size_t fido_hid_report_out_len(void *handle)
{
    (void)handle;
    return CTAP_MAX_REPORT_LEN;
}

int fido_hid_read(void *handle, unsigned char *data, size_t length, int ms)
{
    (void)handle;
    (void)data;
    (void)length;
    (void)ms;
    return -1;
}

int fido_hid_write(void *handle, const unsigned char *data, size_t length)
{
    (void)handle;
    (void)data;
    (void)length;
    return -1;
}

int fido_hid_set_sigmask(void *handle, const fido_sigset_t *sigmask)
{
    (void)handle;
    (void)sigmask;
    return FIDO_ERR_INVALID_ARGUMENT;
}

int fido_hid_manifest(fido_dev_info_t *list, size_t capacity, size_t *count)
{
    (void)list;
    (void)capacity;
    *count = 0;
    return FIDO_OK;
}
