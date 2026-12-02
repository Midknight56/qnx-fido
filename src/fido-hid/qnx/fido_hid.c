/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "fido_dev.h"
#include "ctaphid.h"
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/hiddi.h>
#include <sys/hidut.h>
#include <sys/iofunc.h>
#include <sys/dispatch.h>
#include <time.h>
#include <unistd.h>

enum { USAGE_PAGE = 0xf1d0, USAGE = 1, NONCE_BYTES = 8, INIT_REPLY_BYTES = 17 };

struct client {
    rcvid_t id;
    int scoid, coid;
};

struct event_reader {
    struct event_reader *next;
    struct client client;
};

struct open_file {
    iofunc_ocb_t base;
    struct open_file *next;
    struct request *request;
    uint64_t next_event;
    struct event_reader *readers;
};

struct request {
    struct request *next;
    struct open_file *file;
    struct client client;
    uint64_t deadline;
    struct fido_transaction msg;
};

/* The lock protects client state and the report handle. Only the sender calls
 * hidd_send_report. Removal waits for that call before releasing the handle. */
static struct {
    pthread_mutex_t lock;
    pthread_cond_t work;
    struct open_file *opens;
    struct request *queue, **tail, *active;
    hidd_device_instance_t *device;
    struct hidd_report *input, *output;
    uint64_t generation;
    timer_t timer;
    uint64_t armed, epoch, nonce_counter;
    struct ctaphid_channel rx;
    uint32_t sync_cid, cancel_cid;
    uint8_t nonce[NONCE_BYTES], sequence;
    unsigned sent;
    bool started, syncing, sending;
} state = {
    .lock = PTHREAD_MUTEX_INITIALIZER,
    .work = PTHREAD_COND_INITIALIZER,
    .tail = &state.queue
};

static uint64_t now_ns(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (uint64_t)now.tv_sec * 1000000000 + now.tv_nsec;
}

static uint64_t now_ms(void)
{
    return now_ns() / 1000000;
}

static uint32_t read_cid(const uint8_t *bytes)
{
    return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
           ((uint32_t)bytes[2] << 8) | bytes[3];
}

static struct client capture(const resmgr_context_t *ctp)
{
    return (struct client){ctp->rcvid, ctp->info.scoid, ctp->info.coid};
}

static void reply_control(rcvid_t id, void *data, size_t size)
{
    struct _io_devctl_reply header = {.nbytes = size};
    iov_t parts[2];
    SETIOV(&parts[0], &header, sizeof header);
    SETIOV(&parts[1], data, size);
    MsgReplyv(id, EOK, parts, size ? 2 : 1);
}

static void unlink_request(struct request *request)
{
    struct request **link = &state.queue;
    while (*link != request)
        link = &(*link)->next;
    *link = request->next;
    if (!*link)
        state.tail = link;
}

/* A partial or interrupted transfer can leave a reply on the same channel.
 * Match an INIT nonce before allowing the next command onto that key. */
static void interrupt_wire(void)
{
    if (!state.active || !state.started || state.syncing)
        return;
    const struct fido_transaction *msg = &state.active->msg;
    if (msg->cid == CTAPHID_BROADCAST)
        return;
    state.sync_cid = msg->cid;
    if (msg->command == CTAPHID_CBOR && state.sent == msg->length)
        state.cancel_cid = msg->cid;
}

static void complete(struct request *request, enum fido_status status,
                     const struct ctaphid_reassembler *rx, int error)
{
    struct fido_transaction *msg = &request->msg;
    msg->status = status;
    msg->wire_error = 0;
    msg->length = 0;
    memset(msg->reserved, 0, sizeof msg->reserved);
    memset(msg->padding, 0, sizeof msg->padding);
    if (rx && status == FIDO_OK) {
        msg->command = rx->command;
        msg->length = rx->length;
        memcpy(msg->data, rx->payload, rx->length);
    } else if (rx && rx->command == CTAPHID_ERROR) {
        msg->command = CTAPHID_ERROR;
        msg->wire_error = rx->payload[0];
    }
    memset(msg->data + msg->length, 0, sizeof msg->data - msg->length);
    if (error)
        MsgError(request->client.id, error);
    else
        reply_control(request->client.id, msg, sizeof *msg);
    if (request == state.active) {
        state.active = NULL;
        ++state.epoch;
        ctaphid_reset(&state.rx);
    } else {
        unlink_request(request);
    }
    request->file->request = NULL;
    free(request);
}

static void finish_immediate(rcvid_t id, const struct fido_transaction *input,
                             enum fido_status status)
{
    struct fido_transaction output = {
        .cid = input->cid, .timeout_ms = input->timeout_ms,
        .status = status, .command = input->command
    };
    reply_control(id, &output, sizeof output);
}

static uint64_t earlier(uint64_t first, uint64_t second)
{
    return !first || (second && second < first) ? second : first;
}

static void arm_deadline(void)
{
    uint64_t deadline = state.active ? state.active->deadline : 0;
    deadline = earlier(deadline, state.rx.transaction_deadline_ms);
    deadline = earlier(deadline, state.rx.fragment_deadline_ms);
    for (const struct request *request = state.queue; request; request = request->next)
        deadline = earlier(deadline, request->deadline);
    if (deadline == state.armed)
        return;
    struct itimerspec alarm = {.it_value = {deadline / 1000, deadline % 1000 * 1000000}};
    if (timer_settime(state.timer, TIMER_ABSTIME, &alarm, NULL) == -1) {
        perror("fido-hid deadline");
        exit(EXIT_FAILURE);
    }
    state.armed = deadline;
}

static void expire_requests(uint64_t now)
{
    for (struct request *request = state.queue, *next; request; request = next) {
        next = request->next;
        if (now >= request->deadline)
            complete(request, FIDO_TIMEOUT, NULL, 0);
    }
    if (state.active && (now >= state.active->deadline || ctaphid_expire(&state.rx, now))) {
        interrupt_wire();
        complete(state.active, FIDO_TIMEOUT, NULL, 0);
    }
}

static void changed(void)
{
    arm_deadline();
    pthread_cond_broadcast(&state.work);
}

static int deadline_pulse(message_context_t *ctp, int code, unsigned flags, void *handle)
{
    (void)ctp;
    (void)code;
    (void)flags;
    (void)handle;
    pthread_mutex_lock(&state.lock);
    state.armed = 0;
    expire_requests(now_ms());
    changed();
    pthread_mutex_unlock(&state.lock);
    return EOK;
}

static bool next_report(uint8_t packet[CTAPHID_REPORT_BYTES], uint64_t now)
{
    if (!state.active) {
        if (!state.queue)
            return false;
        state.active = state.queue;
        unlink_request(state.active);
        state.started = false;
        state.syncing = state.sync_cid != 0;
        state.sent = 0;
        state.sequence = 0;
        ++state.epoch;
    }
    const struct request *request = state.active;
    const struct fido_transaction *msg = &request->msg;
    if (state.syncing) {
        if (state.started)
            return false;
        uint64_t nonce = ++state.nonce_counter;
        for (size_t i = 0; i < sizeof state.nonce; ++i)
            state.nonce[i] = (uint8_t)(nonce >> (i * 8));
        ctaphid_begin(&state.rx, state.sync_cid,
                      earlier(request->deadline, now + CTAPHID_FRAGMENT_TIMEOUT_MS));
        ctaphid_build_init(packet, state.sync_cid, CTAPHID_INIT, sizeof state.nonce, state.nonce);
        state.started = true;
        return true;
    }
    if (!state.started) {
        ctaphid_begin(&state.rx, msg->cid, request->deadline);
        ctaphid_build_init(packet, msg->cid, msg->command, msg->length, msg->data);
        state.sent = msg->length < CTAPHID_INIT_DATA ? msg->length : CTAPHID_INIT_DATA;
        state.started = true;
        return true;
    }
    if (state.sent == msg->length)
        return false;
    unsigned count = msg->length - state.sent;
    if (count > CTAPHID_CONT_DATA)
        count = CTAPHID_CONT_DATA;
    ctaphid_build_cont(packet, msg->cid, state.sequence++, msg->data + state.sent, count);
    state.sent += count;
    return true;
}

static void *send_reports(void *arg)
{
    (void)arg;
    pthread_mutex_lock(&state.lock);
    for (;;) {
        uint64_t now = now_ms();
        expire_requests(now);
        uint8_t packet[CTAPHID_REPORT_BYTES];
        bool cancel = state.cancel_cid != 0;
        if (cancel) {
            ctaphid_build_init(packet, state.cancel_cid, CTAPHID_CANCEL, 0, NULL);
            state.cancel_cid = 0;
        }
        bool ready = state.output && (cancel || next_report(packet, now));
        arm_deadline();
        if (!ready) {
            pthread_cond_wait(&state.work, &state.lock);
            continue;
        }
        struct hidd_report *output = state.output;
        uint64_t epoch = state.epoch;
        state.sending = true;
        pthread_mutex_unlock(&state.lock);
        int rc = hidd_send_report(output, packet);
        pthread_mutex_lock(&state.lock);
        state.sending = false;
        if (!cancel && rc != EOK && epoch == state.epoch && state.active) {
            interrupt_wire();
            complete(state.active, rc == ENODEV ? FIDO_REMOVED : FIDO_IO_ERROR, NULL, 0);
        }
        changed();
    }
    return NULL;
}

static void reply_event(struct open_file *file, rcvid_t id)
{
    /* Presence alternates from absent. Each open keeps its place in that sequence. */
    struct fido_event event = {
        .code = (file->next_event & 1) ? FIDO_INSERT : FIDO_REMOVE,
        .generation = (uint32_t)file->next_event
    };
    if (MsgReply(id, sizeof event, &event, sizeof event) == EOK)
        ++file->next_event;
}

static void publish_presence(void)
{
    ++state.generation;
    for (struct open_file *file = state.opens; file; file = file->next) {
        while (file->readers && file->next_event <= state.generation) {
            struct event_reader *reader = file->readers;
            file->readers = reader->next;
            reply_event(file, reader->client.id);
            free(reader);
        }
    }
}

static int attach_report(struct hidd_connection *connection, hidd_device_instance_t *device,
                         struct hidd_collection *collection, uint16_t type,
                         struct hidd_report **report)
{
    struct hidd_report_instance *instance;
    uint16_t size;
    int rc = hidd_get_report_instance(collection, 0, type, &instance);
    if (rc == EOK)
        rc = hidd_report_len(instance, &size);
    if (rc == EOK && size != CTAPHID_REPORT_BYTES)
        rc = EINVAL;
    if (rc == EOK)
        rc = hidd_report_attach(connection, device, instance, 0, 0, report);
    return rc;
}

static void inserted(struct hidd_connection *connection, hidd_device_instance_t *device)
{
    pthread_mutex_lock(&state.lock);
    bool taken = state.device != NULL;
    pthread_mutex_unlock(&state.lock);
    if (taken)
        return;
    struct hidd_collection **collections;
    uint16_t count;
    if (hidd_get_collections(device, NULL, &collections, &count) != EOK)
        return;
    for (uint16_t i = 0; i < count; ++i) {
        uint16_t page, usage;
        if (hidd_collection_usage(collections[i], &page, &usage) != EOK ||
            page != USAGE_PAGE || usage != USAGE)
            continue;
        struct hidd_report *input, *output;
        if (attach_report(connection, device, collections[i], HID_OUTPUT_REPORT, &output) != EOK)
            continue;
        if (attach_report(connection, device, collections[i], HID_INPUT_REPORT, &input) != EOK) {
            hidd_reports_detach(connection, device);
            continue;
        }
        pthread_mutex_lock(&state.lock);
        state.device = device;
        state.input = input;
        state.output = output;
        publish_presence();
        pthread_mutex_unlock(&state.lock);
        return;
    }
}

static void removed(struct hidd_connection *connection, hidd_device_instance_t *device)
{
    pthread_mutex_lock(&state.lock);
    if (device != state.device) {
        pthread_mutex_unlock(&state.lock);
        return;
    }
    state.device = NULL;
    state.input = state.output = NULL;
    state.sync_cid = state.cancel_cid = 0;
    if (state.active)
        complete(state.active, FIDO_REMOVED, NULL, 0);
    while (state.queue)
        complete(state.queue, FIDO_REMOVED, NULL, 0);
    publish_presence();
    changed();
    while (state.sending)
        pthread_cond_wait(&state.work, &state.lock);
    pthread_mutex_unlock(&state.lock);
    hidd_reports_detach(connection, device);
}

static bool valid_init(const struct ctaphid_channel *channel)
{
    if (channel->rx.length < INIT_REPLY_BYTES)
        return false;
    uint32_t assigned = read_cid(channel->rx.payload + NONCE_BYTES);
    if (channel->cid == CTAPHID_BROADCAST)
        return assigned != 0 && assigned != CTAPHID_BROADCAST;
    return assigned == channel->cid;
}

static void handle_reply(int progress)
{
    struct ctaphid_reassembler *rx = &state.rx.rx;
    if (progress < 0) {
        interrupt_wire();
        complete(state.active, progress == -CTAPHID_MSG_TIMEOUT ? FIDO_TIMEOUT :
                 FIDO_PROTOCOL_ERROR, NULL, 0);
        return;
    }
    if (progress != CTAPHID_COMPLETE || rx->command == CTAPHID_KEEPALIVE)
        return;
    if (rx->command == CTAPHID_ERROR) {
        complete(state.active, FIDO_PROTOCOL_ERROR, rx, 0);
        return;
    }

    uint8_t command = state.syncing ? CTAPHID_INIT : state.active->msg.command;
    if (rx->command != command || (command == CTAPHID_INIT && !valid_init(&state.rx)) ||
        (!state.syncing && state.sent != state.active->msg.length)) {
        interrupt_wire();
        complete(state.active, FIDO_PROTOCOL_ERROR, NULL, 0);
    } else if (state.syncing) {
        state.sync_cid = 0;
        state.syncing = state.started = false;
        ctaphid_reset(&state.rx);
        ++state.epoch;
    } else {
        complete(state.active, FIDO_OK, rx, 0);
    }
}

static bool relevant_report(const uint8_t *packet)
{
    bool is_init = packet[4] == (0x80 | CTAPHID_INIT);
    uint16_t length = ((uint16_t)packet[5] << 8) | packet[6];
    if (state.syncing && state.rx.phase != CTAPHID_RECEIVING && !is_init)
        return false;
    if (is_init && length >= NONCE_BYTES) {
        const uint8_t *nonce = state.syncing ? state.nonce : state.active->msg.data;
        /* An older INIT reply can still be in flight. */
        if ((state.syncing || state.active->msg.command == CTAPHID_INIT) &&
            memcmp(packet + 7, nonce, NONCE_BYTES) != 0)
            return false;
    }
    return true;
}

static void received(struct hidd_connection *connection, struct hidd_report *report, void *data,
                     uint32_t size, uint32_t flags, void *user)
{
    (void)connection;
    (void)user;
    pthread_mutex_lock(&state.lock);
    uint64_t now = now_ms();
    expire_requests(now);
    if (report == state.input && state.active && state.started) {
        if ((flags & HIDD_REPORT_BUFFER_OVERFLOW) || size != CTAPHID_REPORT_BYTES) {
            interrupt_wire();
            complete(state.active, FIDO_IO_ERROR, NULL, 0);
        } else {
            if (relevant_report(data))
                handle_reply(ctaphid_feed(&state.rx, data, now));
        }
    }
    changed();
    pthread_mutex_unlock(&state.lock);
}

static iofunc_ocb_t *allocate_open(resmgr_context_t *ctp, iofunc_attr_t *attr)
{
    (void)ctp;
    (void)attr;
    struct open_file *file = calloc(1, sizeof *file);
    if (!file)
        return NULL;
    pthread_mutex_lock(&state.lock);
    file->next_event = state.generation;
    file->next = state.opens;
    state.opens = file;
    pthread_mutex_unlock(&state.lock);
    return &file->base;
}

static void abort_request(struct request *request, int error)
{
    if (request == state.active)
        interrupt_wire();
    complete(request, FIDO_CANCELLED, NULL, error);
}

static void free_open(iofunc_ocb_t *ocb)
{
    struct open_file *file = (struct open_file *)ocb;
    pthread_mutex_lock(&state.lock);
    struct open_file **link = &state.opens;
    while (*link != file)
        link = &(*link)->next;
    *link = file->next;
    if (file->request)
        abort_request(file->request, EBADF);
    while (file->readers) {
        struct event_reader *reader = file->readers;
        file->readers = reader->next;
        MsgError(reader->client.id, EBADF);
        free(reader);
    }
    changed();
    pthread_mutex_unlock(&state.lock);
    free(file);
}

static int read_event(resmgr_context_t *ctp, io_read_t *msg, iofunc_ocb_t *ocb)
{
    int nonblock;
    int rc = iofunc_read_verify(ctp, msg, ocb, &nonblock);
    if (rc != EOK)
        return rc;
    if (ctp->rcvid == 0 || (msg->i.xtype & _IO_XTYPE_MASK) != _IO_XTYPE_NONE)
        return EINVAL;
    if (msg->i.nbytes == 0)
        return EOK;
    if (msg->i.nbytes < sizeof(struct fido_event))
        return EINVAL;
    struct open_file *file = (struct open_file *)ocb;
    pthread_mutex_lock(&state.lock);
    rc = EAGAIN;
    if (file->next_event <= state.generation) {
        reply_event(file, ctp->rcvid);
        rc = _RESMGR_NOREPLY;
    } else if (!nonblock) {
        struct event_reader *reader = malloc(sizeof *reader);
        rc = ENOMEM;
        if (reader) {
            *reader = (struct event_reader){.client = capture(ctp)};
            struct event_reader **tail = &file->readers;
            while (*tail)
                tail = &(*tail)->next;
            *tail = reader;
            rc = _RESMGR_NOREPLY;
        }
    }
    pthread_mutex_unlock(&state.lock);
    return rc;
}

static int submit(resmgr_context_t *ctp, const struct fido_transaction *msg, struct open_file *file)
{
    uint64_t deadline = now_ms() + (msg->timeout_ms ? msg->timeout_ms : CTAPHID_DEFAULT_TIMEOUT_MS);
    enum fido_status status = FIDO_OK;
    if (msg->length > FIDO_MAX_PAYLOAD || (msg->command & 0x80) || !msg->cid ||
        (msg->command == CTAPHID_INIT && msg->length != NONCE_BYTES) ||
        (msg->cid == CTAPHID_BROADCAST && msg->command != CTAPHID_INIT))
        status = FIDO_BAD_REQUEST;
    pthread_mutex_lock(&state.lock);
    expire_requests(now_ms());
    if (status == FIDO_OK && !state.device)
        status = FIDO_REMOVED;
    if (status == FIDO_OK && file->request)
        status = FIDO_BUSY;
    if (status != FIDO_OK) {
        finish_immediate(ctp->rcvid, msg, status);
    } else {
        struct request *request = malloc(sizeof *request);
        if (!request) {
            finish_immediate(ctp->rcvid, msg, FIDO_IO_ERROR);
        } else {
            *request = (struct request){
                .file = file, .client = capture(ctp), .deadline = deadline, .msg = *msg
            };
            file->request = request;
            *state.tail = request;
            state.tail = &request->next;
        }
    }
    changed();
    pthread_mutex_unlock(&state.lock);
    return _RESMGR_NOREPLY;
}

static bool sized(const resmgr_context_t *ctp, const io_devctl_t *msg, size_t in, size_t out)
{
    size_t input_size = sizeof msg->i + in;
    size_t output_size = sizeof msg->o + out;
    return ctp->rcvid > 0 && ctp->offset == 0 &&
           msg->i.nbytes == (in ? in : out) &&
           ctp->size == input_size && ctp->info.srcmsglen == (ssize_t)input_size &&
           ctp->info.dstmsglen >= (ssize_t)output_size;
}

static int control(resmgr_context_t *ctp, io_devctl_t *msg, iofunc_ocb_t *ocb)
{
    struct open_file *file = (struct open_file *)ocb;
    int rc = iofunc_devctl_default(ctp, msg, ocb);
    if (rc != _RESMGR_DEFAULT)
        return rc;
    switch (msg->i.dcmd) {
    case FIDO_DCMD_INFO: {
        if (!sized(ctp, msg, 0, sizeof(struct fido_info)))
            return EINVAL;
        pthread_mutex_lock(&state.lock);
        struct fido_info info = {
            .abi_version = FIDO_ABI_VERSION, .generation = (uint32_t)state.generation,
            .usage_page = USAGE_PAGE, .usage = USAGE, .report_bytes = CTAPHID_REPORT_BYTES,
            .present = state.device != NULL
        };
        pthread_mutex_unlock(&state.lock);
        reply_control(ctp->rcvid, &info, sizeof info);
        return _RESMGR_NOREPLY;
    }
    case FIDO_DCMD_TRANSACTION:
        if (!sized(ctp, msg, sizeof(struct fido_transaction), sizeof(struct fido_transaction)))
            return EINVAL;
        if ((ocb->ioflag & (_IO_FLAG_RD | _IO_FLAG_WR)) != (_IO_FLAG_RD | _IO_FLAG_WR))
            return EBADF;
        return submit(ctp, _IO_INPUT_PAYLOAD(msg), file);
    case FIDO_DCMD_CANCEL:
        if (!sized(ctp, msg, 0, 0))
            return EINVAL;
        if (!(ocb->ioflag & _IO_FLAG_WR))
            return EBADF;
        pthread_mutex_lock(&state.lock);
        expire_requests(now_ms());
        if (file->request)
            abort_request(file->request, 0);
        changed();
        pthread_mutex_unlock(&state.lock);
        reply_control(ctp->rcvid, NULL, 0);
        return _RESMGR_NOREPLY;
    default:
        return ENOTTY;
    }
}

static bool matches(struct client client, const resmgr_context_t *ctp, bool closing)
{
    if (!closing)
        return client.id == ctp->rcvid;
    return client.scoid == ctp->info.scoid && client.coid == ctp->info.coid;
}

static void abandon(resmgr_context_t *ctp, struct open_file *file, bool closing)
{
    pthread_mutex_lock(&state.lock);
    int error = closing ? EBADF : -1;
    if (file->request && matches(file->request->client, ctp, closing))
        abort_request(file->request, error);
    struct event_reader **link = &file->readers;
    while (*link) {
        struct event_reader *reader = *link;
        if (matches(reader->client, ctp, closing)) {
            MsgError(reader->client.id, error);
            *link = reader->next;
            free(reader);
        } else {
            link = &reader->next;
        }
    }
    changed();
    pthread_mutex_unlock(&state.lock);
}

static int close_dup(resmgr_context_t *ctp, io_close_t *msg, iofunc_ocb_t *ocb)
{
    abandon(ctp, (struct open_file *)ocb, true);
    return iofunc_close_dup_default(ctp, msg, ocb);
}

static int unblock(resmgr_context_t *ctp, io_pulse_t *msg, iofunc_ocb_t *ocb)
{
    int rc = iofunc_unblock_default(ctp, msg, ocb);
    if (rc != _RESMGR_DEFAULT)
        return rc;
    struct _msg_info info;
    if (MsgInfo(ctp->rcvid, &info) != -1 && (info.flags & _NTO_MI_UNBLOCK_REQ))
        abandon(ctp, (struct open_file *)ocb, false);
    return _RESMGR_NOREPLY;
}

static int start_timer(dispatch_t *dispatch)
{
    int code = pulse_attach(dispatch, MSG_FLAG_ALLOC_PULSE, 0, deadline_pulse, NULL);
    if (code == -1)
        return -1;
    int coid = message_connect(dispatch, MSG_FLAG_SIDE_CHANNEL);
    if (coid == -1)
        return -1;
    struct sigevent event;
    SIGEV_PULSE_INIT(&event, coid, SIGEV_PULSE_PRIO_INHERIT, code, 0);
    return timer_create(CLOCK_MONOTONIC, &event, &state.timer);
}

static int run(void)
{
    state.nonce_counter = now_ns();
    dispatch_t *dispatch = dispatch_create();
    if (!dispatch)
        return errno;
    static iofunc_attr_t attr;
    static iofunc_funcs_t hooks = {
        .nfuncs = _IOFUNC_NFUNCS, .ocb_calloc = allocate_open, .ocb_free = free_open
    };
    static iofunc_mount_t mount = {.funcs = &hooks};
    iofunc_attr_init(&attr, S_IFCHR | 0600, NULL, NULL);
    attr.mount = &mount;
    resmgr_connect_funcs_t connect;
    resmgr_io_funcs_t io;
    iofunc_func_init(_RESMGR_CONNECT_NFUNCS, &connect, _RESMGR_IO_NFUNCS, &io);
    io.read = read_event;
    io.devctl = control;
    io.close_dup = close_dup;
    io.unblock = unblock;
    resmgr_attr_t options = {.msg_max_size = sizeof(io_devctl_t) + sizeof(struct fido_transaction)};

    hidd_device_ident_t filter = {
        HIDD_CONNECT_WILDCARD, HIDD_CONNECT_WILDCARD, HIDD_CONNECT_WILDCARD
    };
    hidd_funcs_t callbacks = {
        .nentries = _HIDDI_NFUNCS, .insertion = inserted, .removal = removed, .report = received
    };
    hidd_connect_parm_t params = {
        .vhid = HID_VERSION, .vhidd = HIDD_VERSION, .device_ident = &filter,
        .funcs = &callbacks, .connect_wait = 3
    };
    struct hidd_connection *connection;
    if (start_timer(dispatch) == -1)
        return errno;
    int rc = hidd_connect(&params, &connection);
    if (rc != EOK)
        return rc;
    pthread_t sender;
    rc = pthread_create(&sender, NULL, send_reports, NULL);
    if (rc != EOK)
        return rc;
    if (resmgr_attach(dispatch, &options, FIDO_DEVICE_PATH, _FTYPE_ANY, 0, &connect, &io, &attr) == -1)
        return errno;
    dispatch_context_t *context = dispatch_context_alloc(dispatch);
    if (!context)
        return errno;
    for (;;) {
        dispatch_context_t *ready = dispatch_block(context);
        if (ready)
            dispatch_handler(ready);
        else if (errno != EINTR)
            return errno;
    }
}

int main(void)
{
    int rc = run();
    fprintf(stderr, "fido-hid: %s\n", strerror(rc));
    return EXIT_FAILURE;
}
