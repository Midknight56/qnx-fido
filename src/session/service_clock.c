/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "session.h"

#include <signal.h>
#include <spawn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

static int clock_write(void)
{
    struct timespec current;
    if (clock_gettime(CLOCK_REALTIME, &current) == -1)
        return 2;
    if (clock_settime(CLOCK_REALTIME, &current) == 0)
        return 0;
    return errno == EPERM ? 1 : 2;
}

static int serve(char *deadline_arg, int64_t deadline)
{
    pid_t child;
    char *args[] = {SERVICE_CLOCK, "worker", deadline_arg, NULL};
    char *environment[] = {NULL};
    int error = posix_spawn(&child, SERVICE_CLOCK, NULL, NULL, args, environment);
    if (error != 0) {
        fprintf(stderr, "Start service worker: %s\n", strerror(error));
        return 2;
    }

    int status = 0;
    if (write(STDOUT_FILENO, &child, sizeof child) != (ssize_t)sizeof child) {
        perror("Report service worker");
        status = 2;
    } else {
        struct pollfd input = {.fd = STDIN_FILENO, .events = POLLIN};
        while (poll_until(&input, 1, deadline) > 0) {
            char command;
            if (read(STDIN_FILENO, &command, 1) != 1)
                break;
            int64_t now = now_ms();
            if (now < 0 || now >= deadline)
                break;
            if (command != 'C') {
                status = 2;
                break;
            }
            char reply = (char)('0' + clock_write());
            if (write(STDOUT_FILENO, &reply, 1) != 1)
                break;
        }
    }
    kill(child, SIGKILL);
    while (waitpid(child, NULL, 0) == -1 && errno == EINTR) {}
    return status;
}

int main(int argc, char **argv)
{
    if (getuid() != SERVICE_UID || geteuid() != SERVICE_UID ||
        getgid() != SERVICE_GID || getegid() != SERVICE_GID)
        return 2;
    if (argc == 2 && strcmp(argv[1], "locked") == 0)
        return clock_write();
    if (argc != 3)
        return 2;

    char *end;
    errno = 0;
    int64_t deadline = strtoll(argv[2], &end, 10);
    if (errno || end == argv[2] || *end)
        return 2;
    int64_t now = now_ms();
    if (now < 0 || deadline <= now || deadline - now > MAX_SECONDS * 1000) {
        fputs("Invalid service deadline\n", stderr);
        return 2;
    }

    if (strcmp(argv[1], "worker") == 0) {
        close(STDOUT_FILENO);
        poll_until(NULL, 0, deadline);
        return 0;
    }
    if (strcmp(argv[1], "serve") != 0 || signal(SIGPIPE, SIG_IGN) == SIG_ERR)
        return 2;
    return serve(argv[2], deadline);
}
