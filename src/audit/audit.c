/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "audit.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

int audit_open(void)
{
    struct stat info;
    int fd = open("/opt/keygate/var/audit.tsv",
        O_WRONLY | O_CREAT | O_APPEND | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC, 0600);
    if (fd == -1)
        return -1;
    if (fstat(fd, &info) == 0 && S_ISREG(info.st_mode) && info.st_uid == 0 &&
        (info.st_mode & 07777) == 0600 && info.st_nlink == 1)
        return fd;
    close(fd);
    errno = EACCES;
    return -1;
}

int audit_record(int fd, const char *key, const char *action, const char *result)
{
    time_t now = time(NULL);
    struct tm utc;
    char stamp[24];
    char line[160];
    if (now == (time_t)-1 || !gmtime_r(&now, &utc) ||
        strftime(stamp, sizeof stamp, "%Y-%m-%dT%H:%M:%SZ", &utc) != 20)
        return -1;

    int size = snprintf(line, sizeof line, "%s\t%s\t%s\t%s\n", stamp, key, action, result);
    if (size <= 0 || (size_t)size >= sizeof line)
        return -1;
    ssize_t written;
    do {
        written = write(fd, line, (size_t)size);
    } while (written == -1 && errno == EINTR);
    return written == size && fsync(fd) == 0 ? 0 : -1;
}
