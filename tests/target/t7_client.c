/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ctaphid.h"
#include "fido_dev.h"

#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

enum {
    PROBES_PER_CLIENT = 50000,
    TAG_SILENT = 0xf1, TAG_HELD = 0xf2, TAG_QUEUED = 0xf3, TAG_REMOVE = 0xf4
};

static atomic_uint submitted, completed, refusals, framing, load_done;
static const struct timespec poll_delay = {.tv_nsec = 20000000};

struct client {
    int fd;
    uint32_t channel;
    uint8_t id;
};

struct fault_call {
    struct client client;
    uint8_t tag;
    unsigned deadline_ms;
    enum fido_status status;
    atomic_bool done;
};

static void counts(FILE *out)
{
    unsigned replies = atomic_load(&completed);
    fprintf(out, "T7 device submitted=%u completed=%u expected_refusals=%u "
            "framing_errors=%u outstanding=%u load=%u\n", atomic_load(&submitted), replies,
            atomic_load(&refusals), atomic_load(&framing),
            atomic_load(&submitted) - replies, atomic_load(&load_done));
}

static void require(bool ok, const char *step)
{
    if (!ok) {
        fprintf(stderr, "FAIL T7: %s\n", step);
        counts(stderr);
        _Exit(1);
    }
}

static void deadline(int signum)
{
    (void)signum;
    static const char message[] = "FAIL T7: guest case deadline expired\n";
    (void)write(STDERR_FILENO, message, sizeof message - 1);
    _Exit(1);
}

static void expect_frame(bool ok, const char *step)
{
    if (!ok)
        atomic_fetch_add(&framing, 1);
    require(ok, step);
}

static void exchange(int fd, struct fido_transaction *msg, enum fido_status status)
{
    atomic_fetch_add(&submitted, 1);
    int rc = devctl(fd, FIDO_DCMD_TRANSACTION, msg, sizeof *msg, NULL);
    atomic_fetch_add(&completed, 1);
    require(rc == EOK, "device call did not return a status");
    if (msg->status != status)
        fprintf(stderr, "T7 expected device status %u, got %u\n",
                (unsigned)status, (unsigned)msg->status);
    expect_frame(msg->status != FIDO_PROTOCOL_ERROR, "unexpected key packet error");
    require(msg->status == status, "unexpected device status");
    expect_frame(msg->wire_error == 0 && msg->reserved[0] == 0 && msg->reserved[1] == 0 &&
                 msg->padding[0] == 0 && msg->padding[1] == 0 && msg->padding[2] == 0,
                 "invalid reply fields");
    if (status != FIDO_OK) {
        expect_frame(msg->length == 0, "fault reply carried data");
        atomic_fetch_add(&refusals, 1);
    }
}

static void allocate(struct client *client, uint8_t phase)
{
    const uint8_t nonce[] = {'T', '7', client->id, phase, 0x91, 0xe3, 0x20, 0x5c};
    struct fido_transaction msg = {
        .cid = CTAPHID_BROADCAST, .command = CTAPHID_INIT, .timeout_ms = 5000,
        .length = sizeof nonce
    };
    memcpy(msg.data, nonce, sizeof nonce);
    exchange(client->fd, &msg, FIDO_OK);
    expect_frame(msg.command == CTAPHID_INIT && msg.length == 17 &&
                 memcmp(msg.data, nonce, sizeof nonce) == 0, "invalid channel reply");
    client->channel = (uint32_t)msg.data[8] << 24 | (uint32_t)msg.data[9] << 16 |
                      (uint32_t)msg.data[10] << 8 | msg.data[11];
    expect_frame(client->channel != 0 && client->channel != CTAPHID_BROADCAST,
                 "invalid channel number");
}

static void ping(struct client client, const uint8_t *data, size_t length,
                 unsigned deadline_ms, enum fido_status status)
{
    struct fido_transaction msg = {
        .cid = client.channel, .command = CTAPHID_PING, .timeout_ms = deadline_ms,
        .length = length
    };
    memcpy(msg.data, data, length);
    exchange(client.fd, &msg, status);
    if (status == FIDO_OK)
        expect_frame(msg.command == CTAPHID_PING && msg.length == length &&
                     memcmp(msg.data, data, length) == 0, "echo command, length or bytes differ");
}

static struct fido_info info(int fd)
{
    struct fido_info result = {0};
    require(devctl(fd, FIDO_DCMD_INFO, &result, sizeof result, NULL) == EOK,
            "read the device state");
    require(result.abi_version == FIDO_ABI_VERSION && result.reserved == 0,
            "device state fields");
    return result;
}

static void event_is(int fd, enum fido_event_code code, uint32_t generation)
{
    struct fido_event event;
    require(read(fd, &event, sizeof event) == sizeof event, "read a presence event");
    require(event.code == code && event.generation == generation,
            "unexpected presence event or generation");
}

static void *fault_ping(void *argument)
{
    struct fault_call *call = argument;
    ping(call->client, &call->tag, 1, call->deadline_ms, call->status);
    atomic_store(&call->done, true);
    return NULL;
}

static void run_overlap(struct client first, struct client second)
{
    alarm(35);
    struct fault_call held = {.client = first, .tag = TAG_HELD, .deadline_ms = 20000,
                              .status = FIDO_OK};
    pthread_t thread;
    puts("T7 HOLD");
    require(pthread_create(&thread, NULL, fault_ping, &held) == EOK, "start held client");
    struct stat marker;
    while (stat("/tmp/keygate-t7/held-seen", &marker) == -1) {
        require(errno == ENOENT, "check held request signal");
        nanosleep(&poll_delay, NULL);
    }
    const uint8_t queued = TAG_QUEUED;
    ping(second, &queued, 1, 700, FIDO_TIMEOUT);
    require(!atomic_load(&held.done), "held client returned before release");
    require(atomic_load(&submitted) - atomic_load(&completed) == 1,
            "one held request must remain before release");
    puts("T7 RELEASE");
    require(pthread_join(thread, NULL) == EOK, "join held client");
    const uint8_t echo = 'q';
    ping(second, &echo, 1, 5000, FIDO_OK);
    puts("PASS T7: both clients resolved after one waited in the queue");
}

static void run_removal(struct client first, uint32_t generation)
{
    alarm(25);
    struct fault_call removed = {.client = first, .tag = TAG_REMOVE, .deadline_ms = 20000,
                                 .status = FIDO_REMOVED};
    pthread_t thread;
    puts("T7 REMOVE");
    require(pthread_create(&thread, NULL, fault_ping, &removed) == EOK, "start removal client");
    event_is(first.fd, FIDO_REMOVE, generation + 1);
    require(pthread_join(thread, NULL) == EOK, "join removal client");
    struct fido_info absent = info(first.fd);
    require(!absent.present && absent.generation == generation + 1, "device state after removal");
    const uint8_t echo = 'a';
    ping(first, &echo, 1, 3000, FIDO_REMOVED);
    puts("PASS T7: removal ended the active request and refused a new one");
    puts("T7 REMOVED");
}

static void *load(void *argument)
{
    struct client *client = argument;
    static const size_t frame_edges[] = {57, 58, 116, 117, 192};
    for (uint32_t sequence = 0; sequence < PROBES_PER_CLIENT; ++sequence) {
        uint8_t data[192] = {'L', client->id, sequence >> 24, sequence >> 16,
                             sequence >> 8, sequence};
        size_t length = sequence % 128 == 0 ? frame_edges[(sequence / 128) % 5] : 16;
        for (size_t i = 6; i < length; ++i)
            data[i] = (uint8_t)(client->id * 31 + sequence * 17 + i * 13);
        ping(*client, data, length, 10000, FIDO_OK);
        unsigned checked = atomic_fetch_add(&load_done, 1) + 1;
        if (checked % 10000 == 0)
            printf("T7 load checked=%u\n", checked);
    }
    return NULL;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    require(signal(SIGALRM, deadline) != SIG_ERR, "set case deadline");
    alarm(25);
    struct client first = {.fd = open(FIDO_DEVICE_PATH, O_RDWR), .id = 1};
    struct client second = {.fd = open(FIDO_DEVICE_PATH, O_RDWR), .id = 2};
    require(first.fd >= 0 && second.fd >= 0, "open two device clients");
    struct fido_info initial = info(first.fd);
    require(initial.present && initial.report_bytes == CTAPHID_REPORT_BYTES, "key is attached");
    event_is(first.fd, FIDO_INSERT, initial.generation);
    event_is(second.fd, FIDO_INSERT, initial.generation);
    allocate(&first, 1);
    allocate(&second, 1);
    expect_frame(first.channel != second.channel, "clients share a channel number");

    const uint8_t silent = TAG_SILENT, echo = 's';
    alarm(12);
    ping(first, &silent, 1, 1200, FIDO_TIMEOUT);
    require(info(first.fd).present, "silent key disappeared");
    ping(first, &echo, 1, 5000, FIDO_OK);
    puts("PASS T7: silent key gave a timeout and the same channel recovered");

    run_overlap(first, second);
    run_removal(first, initial.generation);

    alarm(25);
    event_is(first.fd, FIDO_INSERT, initial.generation + 2);
    event_is(second.fd, FIDO_REMOVE, initial.generation + 1);
    event_is(second.fd, FIDO_INSERT, initial.generation + 2);
    struct fido_info attached = info(second.fd);
    require(attached.present && attached.generation == initial.generation + 2,
            "device state after reconnect");
    allocate(&first, 2);
    allocate(&second, 2);
    expect_frame(first.channel != second.channel, "clients share a channel after reconnect");
    ping(first, &echo, 1, 5000, FIDO_OK);
    puts("PASS T7: a new key generation answered on the existing device handles");

    alarm(14400); /* 100000 transactions take about 90 min with 14 other guests on the host */
    pthread_t threads[2];
    require(pthread_create(&threads[0], NULL, load, &first) == EOK, "start first load client");
    require(pthread_create(&threads[1], NULL, load, &second) == EOK, "start second load client");
    require(pthread_join(threads[0], NULL) == EOK && pthread_join(threads[1], NULL) == EOK,
            "join both load clients");
    require(atomic_load(&load_done) == 2 * PROBES_PER_CLIENT && atomic_load(&refusals) == 4 &&
            atomic_load(&submitted) == atomic_load(&completed) && atomic_load(&framing) == 0,
            "bad final device counts");
    struct fido_info steady = info(first.fd);
    require(steady.present && steady.generation == attached.generation,
            "key presence changed during load");
    close(second.fd);
    close(first.fd);
    counts(stdout);
    return 0;
}
