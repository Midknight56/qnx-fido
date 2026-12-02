/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#define _GNU_SOURCE
#include "hidlink_proto.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

enum bridge_result { BRIDGE_DONE, BRIDGE_ERROR, BRIDGE_RECONNECT };
enum { HEARTBEAT_MS = 1000, RECONNECT_SECONDS = 5 };

struct key_input {
    /* Room for a wrong size or a numbered raw report. */
    uint8_t bytes[HIDLINK_REPORT_BYTES + 1];
    size_t used;
};

static int send_bytes(int fd, const uint8_t *data, size_t length)
{
    for (size_t sent = 0; sent < length;) {
        ssize_t count = send(fd, data + sent, length - sent, MSG_NOSIGNAL);
        if (count < 0 && errno == EINTR)
            continue;
        if (count <= 0) {
            perror("send");
            return 1;
        }
        sent += (size_t)count;
    }
    return 0;
}

static int send_frame(int fd, uint8_t type, const uint8_t *data, size_t size)
{
    uint8_t frame[HIDLINK_MAX_DESCRIPTOR + HIDLINK_OVERHEAD];
    size_t length = hidlink_encode(frame, sizeof frame, type, data, size);
    return length == 0 || send_bytes(fd, frame, length);
}

static int open_softkey(const char *program, const char *touch_file, pid_t *child)
{
    int pair[2];
    if (socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, pair) < 0) {
        perror("open software key channel");
        return -1;
    }
    *child = fork();
    if (*child == 0) {
        close(pair[0]);
        if (dup2(pair[1], STDIN_FILENO) < 0 || dup2(pair[1], STDOUT_FILENO) < 0) {
            perror("connect software key channel");
            _exit(1);
        }
        close(pair[1]);
        if (touch_file)
            execlp("python3", "python3", "-B", program, "--touch-file", touch_file, (char *)NULL);
        else
            execlp("python3", "python3", "-B", program, (char *)NULL);
        perror("start software key");
        _exit(1);
    }
    close(pair[1]);
    if (*child < 0) {
        perror("start software key");
        close(pair[0]);
        return -1;
    }
    return pair[0];
}

static int send_to_key(int source, int raw, const uint8_t *report)
{
    if (!raw)
        return send_bytes(source, report, HIDLINK_REPORT_BYTES);

    /* Linux expects a zero report ID on writes to an unnumbered device. */
    uint8_t packet[1 + HIDLINK_REPORT_BYTES] = {0};
    memcpy(packet + 1, report, HIDLINK_REPORT_BYTES);
    ssize_t count;
    do {
        count = write(source, packet, sizeof packet);
    } while (count < 0 && errno == EINTR);
    if (count < 0)
        perror("write raw report");
    else if (count != (ssize_t)sizeof packet)
        fputs("short write to raw device\n", stderr);
    return count != (ssize_t)sizeof packet;
}

static ssize_t read_bytes(int fd, uint8_t *data, size_t length)
{
    ssize_t count;
    do {
        count = read(fd, data, length);
    } while (count < 0 && errno == EINTR);
    if (count < 0)
        perror("read report");
    return count;
}

static int64_t monotonic_ms(void)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static enum bridge_result bridge_reports(int link, int source, int raw, int one_report,
                                         struct key_input *input)
{
    struct pollfd peers[] = {{link, POLLIN, 0}, {source, POLLIN, 0}};
    uint8_t frame[HIDLINK_REPORT_BYTES + HIDLINK_OVERHEAD];
    size_t frame_used = 0;
    int64_t heartbeat_at = monotonic_ms() + HEARTBEAT_MS;

    while (1) {
        if (input->used == HIDLINK_REPORT_BYTES) {
            if (send_frame(link, HIDLINK_INPUT, input->bytes, input->used)) {
                if (!one_report)
                    input->used = 0;
                return BRIDGE_RECONNECT;
            }
            input->used = 0;
            if (one_report)
                return BRIDGE_DONE;
        }
        int64_t remaining = heartbeat_at - monotonic_ms();
        if (remaining <= 0) {
            if (send_frame(link, HIDLINK_HEARTBEAT, NULL, 0))
                return BRIDGE_RECONNECT;
            heartbeat_at = monotonic_ms() + HEARTBEAT_MS;
            remaining = HEARTBEAT_MS;
        }
        int ready = poll(peers, 2, (int)remaining);
        if (ready < 0) {
            if (errno == EINTR)
                continue;
            perror("wait for report");
            return BRIDGE_ERROR;
        }
        if (ready == 0)
            continue;

        if (peers[0].revents) {
            size_t limit = frame_used < HIDLINK_HEADER ? HIDLINK_HEADER : sizeof frame;
            ssize_t count = recv(link, frame + frame_used, limit - frame_used, 0);
            if (count < 0) {
                if (errno == EINTR)
                    continue;
                perror("read link");
                return BRIDGE_RECONNECT;
            }
            if (count == 0) {
                if (frame_used)
                    return BRIDGE_RECONNECT;
                if (one_report)
                    fputs("link closed before stdin report was sent\n", stderr);
                return one_report ? BRIDGE_ERROR : BRIDGE_DONE;
            }
            frame_used += (size_t)count;
            if (frame_used == HIDLINK_HEADER &&
                (frame[0] != HIDLINK_OUTPUT || frame[1] != 0 || frame[2] != HIDLINK_REPORT_BYTES)) {
                fputs("invalid link output header\n", stderr);
                return BRIDGE_ERROR;
            }
            if (frame_used == sizeof frame) {
                if (hidlink_xor(frame, sizeof frame) != 0) {
                    fputs("invalid link output check byte\n", stderr);
                    return BRIDGE_ERROR;
                }
                if (!one_report && send_to_key(source, raw, frame + HIDLINK_HEADER))
                    return BRIDGE_ERROR;
                frame_used = 0;
            }
        }
        if (peers[1].revents) {
            size_t capacity = raw ? sizeof input->bytes : HIDLINK_REPORT_BYTES - input->used;
            ssize_t count = read_bytes(source, input->bytes + input->used, capacity);
            if (count < 0)
                return BRIDGE_ERROR;
            if (count == 0) {
                fputs(one_report ? "expected 64 report bytes on stdin\n" : "key source closed\n", stderr);
                return BRIDGE_ERROR;
            }
            if (raw && count != HIDLINK_REPORT_BYTES) {
                fputs("expected 64 bytes from unnumbered raw device\n", stderr);
                return BRIDGE_ERROR;
            }
            input->used += (size_t)count;
        }
    }
}

static int run_bridge(long port, int source, int raw, int one_report)
{
    struct sockaddr_in peer = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port),
                                .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    struct key_input input = {0};
    for (;;) {
        int link = socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (link < 0 || connect(link, (struct sockaddr *)&peer, sizeof peer) < 0) {
            perror("open link");
            if (link >= 0)
                close(link);
            return 1;
        }

        enum bridge_result result = BRIDGE_RECONNECT;
        if (!send_frame(link, HIDLINK_DESCRIPTOR, hidlink_fido_descriptor, sizeof hidlink_fido_descriptor))
            result = bridge_reports(link, source, raw, one_report, &input);
        close(link);
        if (result != BRIDGE_RECONNECT)
            return result == BRIDGE_ERROR;

        /* Let the receiver clear any partial frame before a new descriptor. */
        struct timespec silence = { .tv_sec = RECONNECT_SECONDS };
        while (nanosleep(&silence, &silence) < 0) {
            if (errno == EINTR)
                continue;
            perror("wait before reconnect");
            return 1;
        }
    }
}

int main(int argc, char **argv)
{
    char *end;
    long port = argc >= 2 ? strtol(argv[1], &end, 10) : 0;
    int raw = argc == 4 && strcmp(argv[2], "--hidraw") == 0;
    int software = (argc == 4 || argc == 6) && strcmp(argv[2], "--softkey") == 0;
    if (port <= 0 || port > 65535 || *end ||
        (!raw && !software && argc != 2) ||
        (argc == 6 && strcmp(argv[4], "--touch-file") != 0)) {
        fputs("usage: hidlinkd PORT < report.bin\n"
              "       hidlinkd PORT --hidraw DEVICE\n"
              "       hidlinkd PORT --softkey SCRIPT [--touch-file FILE]\n", stderr);
        return 2;
    }

    int source = -1;
    pid_t child = -1;
    if (raw) {
        source = open(argv[3], O_RDWR | O_CLOEXEC | O_NOCTTY);
        if (source < 0) {
            perror(argv[3]);
            return 1;
        }
    } else if (software) {
        source = open_softkey(argv[3], argc == 6 ? argv[5] : NULL, &child);
        if (source < 0)
            return 1;
    }

    int one_report = source < 0;
    int rc = run_bridge(port, one_report ? STDIN_FILENO : source, raw, one_report);
    if (source >= 0)
        close(source);
    if (child > 0) {
        int status;
        pid_t waited;
        do {
            waited = waitpid(child, &status, 0);
        } while (waited < 0 && errno == EINTR);
        if (waited < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0)
            rc = 1;
    }
    return rc;
}
