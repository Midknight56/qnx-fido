/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "hidlink_proto.h"
#include <arpa/inet.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

static int send_frame(int fd, uint8_t type, const uint8_t *data, size_t size)
{
    uint8_t frame[HIDLINK_MAX_DESCRIPTOR + HIDLINK_OVERHEAD];
    size_t length = hidlink_encode(frame, sizeof frame, type, data, size);
    if (length == 0)
        return 1;
    for (size_t sent = 0; sent < length;) {
        ssize_t count = send(fd, frame + sent, length - sent, MSG_NOSIGNAL);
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

int main(int argc, char **argv)
{
    char *end;
    long port = argc == 2 ? strtol(argv[1], &end, 10) : 0;
    if (port <= 0 || port > 65535 || *end) {
        fputs("usage: hidlinkd PORT < report.bin\n", stderr);
        return 2;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in peer = { .sin_family = AF_INET, .sin_port = htons((uint16_t)port),
                                .sin_addr.s_addr = htonl(INADDR_LOOPBACK) };
    if (fd < 0 || connect(fd, (struct sockaddr *)&peer, sizeof peer) < 0) {
        perror("open link");
        return 1;
    }
    int rc = send_frame(fd, HIDLINK_DESCRIPTOR, hidlink_fido_descriptor, sizeof hidlink_fido_descriptor);
    if (!rc) {
        uint8_t data[HIDLINK_REPORT_BYTES];
        if (fread(data, 1, sizeof data, stdin) != sizeof data) {
            fputs("expected 64 report bytes on stdin\n", stderr);
            rc = 1;
        } else {
            rc = send_frame(fd, HIDLINK_INPUT, data, sizeof data);
        }
    }
    close(fd);
    return rc;
}
