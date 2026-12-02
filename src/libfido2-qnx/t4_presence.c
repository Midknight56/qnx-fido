/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "fido_dev.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 2 || (strcmp(argv[1], "absent") && strcmp(argv[1], "present")))
        return 2;
    int want_present = strcmp(argv[1], "present") == 0;
    int fd = open(FIDO_DEVICE_PATH, O_RDWR);
    if (fd < 0) {
        perror(FIDO_DEVICE_PATH);
        return 1;
    }
    for (int attempt = 0; attempt < 100; ++attempt) {
        struct fido_info info = {0};
        int rc = devctl(fd, FIDO_DCMD_INFO, &info, sizeof info, NULL);
        if (rc != 0) {
            fprintf(stderr, "Device info: %s\n", strerror(rc));
            break;
        }
        if (info.abi_version == FIDO_ABI_VERSION && info.present == want_present) {
            close(fd);
            puts(want_present ? "Software key is attached" : "Device has no key");
            return 0;
        }
        nanosleep(&(struct timespec){.tv_nsec = 100000000}, NULL);
    }
    close(fd);
    fprintf(stderr, "Expected key state %s\n", argv[1]);
    return 1;
}
