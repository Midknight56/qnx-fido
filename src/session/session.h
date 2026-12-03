/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef KEYGATE_SESSION_H
#define KEYGATE_SESSION_H

#include <errno.h>
#include <limits.h>
#include <poll.h>
#include <stdint.h>
#include <time.h>

#define SERVICE_CLOCK "/opt/keygate/bin/service-clock"
#define SERVICE_UID 65534
#define SERVICE_GID 65534
#define MAX_SECONDS 300

static inline int64_t now_ms(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return -1;
    return (int64_t)now.tv_sec * 1000 + now.tv_nsec / 1000000;
}

static inline int64_t now_us(void)
{
    struct timespec now;
    if (clock_gettime(CLOCK_MONOTONIC, &now) != 0)
        return -1;
    return (int64_t)now.tv_sec * 1000000 + now.tv_nsec / 1000;
}

/* A deadline of zero means there is no active privilege to time out. */
static inline int poll_until(struct pollfd *fds, nfds_t size, int64_t deadline)
{
    int timeout = -1;
    if (deadline) {
        int64_t now = now_ms();
        if (now < 0)
            return -1;
        if (now >= deadline)
            return 0;
        int64_t remaining = deadline - now;
        timeout = remaining > INT_MAX ? INT_MAX : (int)remaining;
    }
    return poll(fds, size, timeout);
}

#endif
