/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "fido_dev.h"
#include "ctaphid.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define RELEASE "/tmp/keygate-t3-release"

struct call {
    int fd, rc;
    pthread_t thread;
    atomic_bool done;
    struct fido_transaction message;
};

static void require(bool result, const char *step)
{
    if (!result) {
        fprintf(stderr, "FAIL T3: %s\n", step);
        _Exit(1);
    }
}

static int device_open(int flags)
{
    int fd = open(FIDO_DEVICE_PATH, flags);
    if (fd == -1)
        perror("T3 open " FIDO_DEVICE_PATH);
    require(fd != -1, "device path is missing");
    return fd;
}

static void event_is(int fd, uint32_t code, uint32_t generation)
{
    struct fido_event event;
    require(read(fd, &event, sizeof event) == sizeof event, "read one presence event");
    require(event.code == code && event.generation == generation, "event code and generation");
}

static void info_is(int fd, unsigned present, uint32_t generation)
{
    struct fido_info info;
    memset(&info, 0xa5, sizeof info);
    require(devctl(fd, FIDO_DCMD_INFO, &info, sizeof info, NULL) == EOK, "read device info");
    require(info.abi_version == FIDO_ABI_VERSION && info.present == present &&
            info.generation == generation && info.reserved == 0, "info version and presence");
    if (present)
        require(info.usage_page == 0xf1d0 && info.usage == 1 && info.report_bytes == 64,
                "FIDO usage and report size");
}

static void status_is(const struct fido_transaction *msg, enum fido_status status)
{
    if (msg->status != status)
        fprintf(stderr, "T3 expected status %d, got %u\n", status, msg->status);
    require(msg->status == status, "transaction status");
    require(msg->reserved[0] == 0 && msg->reserved[1] == 0 &&
            msg->padding[0] == 0 && msg->padding[1] == 0 && msg->padding[2] == 0,
            "reply reserved bytes");
    if (status != FIDO_OK)
        require(msg->length == 0, "empty error reply");
    if (status != FIDO_PROTOCOL_ERROR)
        require(msg->wire_error == 0, "wire error only appears on protocol errors");
}

static void exchange(int fd, struct fido_transaction *msg)
{
    require(devctl(fd, FIDO_DCMD_TRANSACTION, msg, sizeof *msg, NULL) == EOK,
            "call transaction");
}

static uint32_t init(int fd, uint8_t tag)
{
    const uint8_t nonce[8] = {0x3a, 0x60, tag, 0x1e, 0x06, 0x6c, 0xeb, 0xb0};
    struct fido_transaction msg = {
        .cid = CTAPHID_BROADCAST, .command = CTAPHID_INIT, .length = sizeof nonce,
        .reserved = {0xab, 0xcd}, .padding = {1, 2, 3}
    };
    memcpy(msg.data, nonce, sizeof nonce);
    exchange(fd, &msg);
    status_is(&msg, FIDO_OK);
    require(msg.command == CTAPHID_INIT && msg.length >= 17, "INIT reply header");
    require(memcmp(msg.data, nonce, sizeof nonce) == 0, "INIT echoed the nonce");
    uint32_t cid = ((uint32_t)msg.data[8] << 24) | ((uint32_t)msg.data[9] << 16) |
                   ((uint32_t)msg.data[10] << 8) | msg.data[11];
    require(cid != 0 && cid != CTAPHID_BROADCAST, "INIT assigned a valid channel");
    return cid;
}

static void *run_call(void *arg)
{
    struct call *call = arg;
    call->rc = devctl(call->fd, FIDO_DCMD_TRANSACTION, &call->message,
                      sizeof call->message, NULL);
    atomic_store(&call->done, true);
    return NULL;
}

static void start_command(struct call *call, int fd, uint32_t cid, uint8_t command,
                          uint8_t tag, unsigned timeout)
{
    call->fd = fd;
    atomic_init(&call->done, false);
    call->message = (struct fido_transaction){
        .cid = cid, .command = command, .timeout_ms = timeout, .length = 1,
        .data = {tag}
    };
    require(pthread_create(&call->thread, NULL, run_call, call) == EOK, "start caller");
}

static void start(struct call *call, int fd, uint32_t cid, uint8_t tag, unsigned timeout)
{
    start_command(call, fd, cid, CTAPHID_PING, tag, timeout);
}

static void finish(struct call *call, enum fido_status status, uint8_t tag)
{
    require(pthread_join(call->thread, NULL) == EOK && call->rc == EOK, "join caller");
    status_is(&call->message, status);
    if (status == FIDO_OK)
        require(call->message.command == CTAPHID_PING &&
                call->message.length == 1 && call->message.data[0] == tag, "one byte echo");
}

static void cancel(int fd)
{
    require(devctl(fd, FIDO_DCMD_CANCEL, NULL, 0, NULL) == EOK, "cancel operation");
}

static unsigned elapsed_ms(struct timespec began)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (unsigned)((now.tv_sec - began.tv_sec) * 1000 +
                      (now.tv_nsec - began.tv_nsec) / 1000000);
}

static void peer_observed_request(void)
{
    for (unsigned i = 0; i < 600; ++i) {
        if (unlink(RELEASE) == 0)
            return;
        require(errno == ENOENT, "read peer signal");
        usleep(10000);
    }
    require(false, "peer did not see the active request");
}

int main(int argc, char **argv)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    alarm(45);
    if (argc == 2 && strcmp(argv[1], "missing") == 0) {
        require(open(FIDO_DEVICE_PATH, O_RDWR) == -1 && errno == ENOENT, "missing path returns ENOENT");
        puts("PASS T3 baseline: device path is absent");
        return 0;
    }

    int first = device_open(O_RDWR);
    int events = device_open(O_RDONLY | O_NONBLOCK);
    info_is(first, 0, 0);
    event_is(first, FIDO_REMOVE, 0);
    event_is(events, FIDO_REMOVE, 0);
    struct fido_event event;
    require(read(events, &event, sizeof event) == -1 && errno == EAGAIN, "empty nonblocking read");
    struct fido_transaction ping = {.command = CTAPHID_PING, .cid = 1, .length = 1};
    exchange(first, &ping);
    status_is(&ping, FIDO_REMOVED);
    struct fido_info info;
    require(devctl(first, FIDO_DCMD_INFO, &info, sizeof info - 1, NULL) == EINVAL,
            "short info record rejected");
    require(devctl(first, FIDO_DCMD_TRANSACTION, &ping, sizeof ping - 1, NULL) == EINVAL,
            "short transaction record rejected");
    require(devctl(first, FIDO_DCMD_CANCEL, &info, sizeof info, NULL) == EINVAL,
            "cancel payload rejected");
    require(devctl(first, __DION(_DCMD_MISC, 0xff), NULL, 0, NULL) == ENOTTY,
            "unknown operation rejected");
    puts("T3 WAITING");

    event_is(first, FIDO_INSERT, 1);
    event_is(events, FIDO_INSERT, 1);
    info_is(first, 1, 1);
    int queued = device_open(O_RDWR);
    int other = device_open(O_RDWR);
    int cancelled = device_open(O_RDWR);
    event_is(queued, FIDO_INSERT, 1);
    uint32_t cid = init(first, 1);
    uint32_t alternate = init(queued, 2);
    require(cid != alternate, "separate channels");
    puts("PASS T3: presence, usage, INIT nonce and channel");

    uint8_t pattern[1024];
    for (unsigned i = 0; i < sizeof pattern; ++i)
        pattern[i] = (uint8_t)(i ^ (i >> 4));
    ping = (struct fido_transaction){.cid = cid, .command = CTAPHID_PING,
                                    .length = sizeof pattern};
    memcpy(ping.data, pattern, sizeof pattern);
    exchange(first, &ping);
    status_is(&ping, FIDO_OK);
    require(ping.command == CTAPHID_PING && ping.length == sizeof pattern &&
            memcmp(ping.data, pattern, sizeof pattern) == 0, "all 1024 PING bytes match");
    puts("PASS T3: 1024 byte echo");

    ping = (struct fido_transaction){.cid = cid, .command = 0x7e};
    exchange(first, &ping);
    status_is(&ping, FIDO_PROTOCOL_ERROR);
    require(ping.command == CTAPHID_ERROR && ping.wire_error == CTAPHID_INVALID_CMD,
            "key protocol error is preserved");
    puts("PASS T3: key error preserved");

    struct call held, waiting, dropped;
    start(&held, first, cid, 'H', 15000);
    peer_observed_request();
    cancel(other);
    start(&waiting, queued, alternate, 'Q', 12000);
    start(&dropped, cancelled, alternate, 'D', 12000);
    ping = (struct fido_transaction){.cid = alternate, .command = CTAPHID_PING,
                                    .length = 1, .timeout_ms = 300, .data = {'X'}};
    exchange(other, &ping);
    status_is(&ping, FIDO_TIMEOUT);
    for (unsigned i = 0; i < 100 && !atomic_load(&dropped.done); ++i) {
        cancel(cancelled);
        usleep(10000);
    }
    require(atomic_load(&dropped.done), "queued cancel completed");
    finish(&dropped, FIDO_CANCELLED, 'D');
    require(!atomic_load(&held.done) && !atomic_load(&waiting.done),
            "queued timeouts and cancel leave other requests pending");
    puts("T3 RELEASE HELD");
    finish(&held, FIDO_OK, 'H');
    finish(&waiting, FIDO_OK, 'Q');
    puts("PASS T3: single active request, queue, queued cancel and queued deadline");

    start(&held, first, cid, 'C', 15000);
    peer_observed_request();
    int duplicate = dup(first);
    require(duplicate != -1, "duplicate owner handle");
    cancel(duplicate);
    finish(&held, FIDO_CANCELLED, 'C');
    close(duplicate);
    puts("PASS T3: active cancel by the owner");
    start(&held, first, cid, 'S', 15000);
    finish(&held, FIDO_OK, 'S');
    puts("PASS T3: late reply discarded before the next request on the same channel");

    start_command(&held, first, cid, CTAPHID_CBOR, 0x04, 15000);
    peer_observed_request();
    cancel(first);
    finish(&held, FIDO_CANCELLED, 0);
    puts("PASS T3: cancelled an active key command");

    struct timespec began;
    clock_gettime(CLOCK_MONOTONIC, &began);
    start(&held, queued, alternate, 'T', 1300);
    finish(&held, FIDO_TIMEOUT, 'T');
    require(elapsed_ms(began) < 4000, "progress did not restart the deadline");
    puts("PASS T3: active deadline despite progress");

    clock_gettime(CLOCK_MONOTONIC, &began);
    start(&held, first, cid, 'G', 15000);
    finish(&held, FIDO_TIMEOUT, 'G');
    require(elapsed_ms(began) < 8000, "fragment gap ended the request before its deadline");
    puts("PASS T3: fragment deadline");

    start(&held, queued, alternate, 'R', 15000);
    peer_observed_request();
    start(&waiting, cancelled, cid, 'Z', 12000);
    ping = (struct fido_transaction){.cid = alternate, .command = CTAPHID_PING,
                                    .length = 1, .timeout_ms = 300, .data = {'X'}};
    exchange(other, &ping);
    status_is(&ping, FIDO_TIMEOUT);
    require(!atomic_load(&held.done) && !atomic_load(&waiting.done), "calls wait before removal");
    puts("T3 REMOVE");
    event_is(first, FIDO_REMOVE, 2);
    event_is(events, FIDO_REMOVE, 2);
    finish(&held, FIDO_REMOVED, 'R');
    finish(&waiting, FIDO_REMOVED, 'Z');
    info_is(first, 0, 2);
    puts("PASS T3: removal ended active and queued requests");
    event_is(first, FIDO_INSERT, 3);
    event_is(events, FIDO_INSERT, 3);
    info_is(first, 1, 3);
    event_is(queued, FIDO_REMOVE, 2);
    event_is(queued, FIDO_INSERT, 3);
    init(first, 3);
    puts("PASS T3: reinsertion reports a fresh generation and can exchange reports");
    close(cancelled);
    close(other);
    close(queued);
    close(events);
    close(first);
    return 0;
}
