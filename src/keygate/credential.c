/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "credential.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define RECORD_NAME "credential"
#define STAGE_NAME "credential.next"
#define LOCK_NAME "credential.lock"

static const unsigned char magic[] = {'K', 'G', '0', '1'};
enum {
    COUNTER_OFFSET = sizeof magic,
    ID_SIZE_OFFSET = COUNTER_OFFSET + sizeof(uint32_t),
    PUBLIC_KEY_OFFSET = ID_SIZE_OFFSET + sizeof(uint16_t),
    RECORD_HEADER_SIZE = PUBLIC_KEY_OFFSET + KEYGATE_PUBLIC_KEY_SIZE
};

static int private_file(const struct stat *info)
{
    return S_ISREG(info->st_mode) && info->st_uid == 0 &&
        (info->st_mode & 07777) == 0600 && info->st_nlink == 1;
}

int keygate_store_open(struct keygate_store *store, const char *path)
{
    struct stat info;
    struct flock lock = {.l_type = F_WRLCK, .l_whence = SEEK_SET};

    store->directory = open(path, O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (store->directory == -1 || fstat(store->directory, &info) == -1 ||
        info.st_uid != 0 || (info.st_mode & 07777) != 0700)
        return -1;

    store->lock = openat(store->directory, LOCK_NAME,
        O_RDWR | O_CREAT | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK, 0600);
    if (store->lock == -1 || fstat(store->lock, &info) == -1 || !private_file(&info))
        return -1;
    int rc;
    do {
        rc = fcntl(store->lock, F_SETLKW, &lock);
    } while (rc == -1 && errno == EINTR);
    return rc;
}

void keygate_store_close(struct keygate_store *store)
{
    if (store->lock != -1)
        close(store->lock);
    if (store->directory != -1)
        close(store->directory);
}

static int read_exact(int fd, unsigned char *data, size_t size)
{
    while (size) {
        ssize_t got = read(fd, data, size);
        if (got == -1 && errno == EINTR)
            continue;
        if (got <= 0)
            return -1;
        size -= (size_t)got;
        data += got;
    }
    return 0;
}

enum keygate_record keygate_store_read(const struct keygate_store *store,
    struct keygate_credential *credential)
{
    enum keygate_record result = KEYGATE_RECORD_ERROR;
    unsigned char header[RECORD_HEADER_SIZE];
    struct stat info;
    uint32_t counter;
    uint16_t id_size;

    int fd = openat(store->directory, RECORD_NAME,
        O_RDONLY | O_NOFOLLOW | O_CLOEXEC | O_NONBLOCK);
    if (fd == -1)
        return errno == ENOENT ? KEYGATE_RECORD_EMPTY : KEYGATE_RECORD_ERROR;
    if (fstat(fd, &info) == -1 || !private_file(&info) ||
        read_exact(fd, header, sizeof header) == -1 ||
        memcmp(header, magic, sizeof magic) != 0)
        goto done;

    memcpy(&id_size, header + ID_SIZE_OFFSET, sizeof id_size);
    credential->id_size = ntohs(id_size);
    if (credential->id_size == 0 || credential->id_size > sizeof credential->id ||
        info.st_size != (off_t)(sizeof header + credential->id_size) ||
        read_exact(fd, credential->id, credential->id_size) == -1)
        goto done;

    memcpy(&counter, header + COUNTER_OFFSET, sizeof counter);
    credential->counter = ntohl(counter);
    memcpy(credential->public_key, header + PUBLIC_KEY_OFFSET, sizeof credential->public_key);
    result = KEYGATE_RECORD_READY;

done:
    close(fd);
    return result;
}

static int write_exact(int fd, const unsigned char *data, size_t size)
{
    while (size) {
        ssize_t written = write(fd, data, size);
        if (written == -1 && errno == EINTR)
            continue;
        if (written <= 0)
            return -1;
        size -= (size_t)written;
        data += written;
    }
    return 0;
}

int keygate_store_save(const struct keygate_store *store,
    const struct keygate_credential *credential)
{
    unsigned char header[RECORD_HEADER_SIZE];
    uint32_t counter = htonl(credential->counter);
    uint16_t id_size = htons((uint16_t)credential->id_size);
    int directory = store->directory;

    memcpy(header, magic, sizeof magic);
    memcpy(header + COUNTER_OFFSET, &counter, sizeof counter);
    memcpy(header + ID_SIZE_OFFSET, &id_size, sizeof id_size);
    memcpy(header + PUBLIC_KEY_OFFSET, credential->public_key, sizeof credential->public_key);

    /* The store lock also guards the staging name after a process stops mid write. */
    if (unlinkat(directory, STAGE_NAME, 0) == -1 && errno != ENOENT)
        return -1;
    int fd = openat(directory, STAGE_NAME,
        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
    if (fd == -1)
        return -1;
    int ok = write_exact(fd, header, sizeof header) == 0 &&
        write_exact(fd, credential->id, credential->id_size) == 0 && fsync(fd) == 0;
    if (close(fd) == -1)
        ok = 0;
    if (ok && renameat(directory, STAGE_NAME, directory, RECORD_NAME) == 0)
        return 0;
    unlinkat(directory, STAGE_NAME, 0);
    return -1;
}
