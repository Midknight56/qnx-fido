/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ctaphid.h"
#include "fido_dev.h"
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

int main(void)
{
    const uint8_t nonce[8] = {0x1d, 0x2b, 0x3a, 0x49, 0x58, 0x67, 0x76, 0x85};
    const uint8_t version[] = {2, 0, 1, 0};
    struct fido_transaction reply = {
        .cid = CTAPHID_BROADCAST, .timeout_ms = 5000,
        .command = CTAPHID_INIT, .length = sizeof nonce
    };
    memcpy(reply.data, nonce, sizeof nonce);

    int fd = open(FIDO_DEVICE_PATH, O_RDWR);
    if (fd < 0)
        return 1;
    int rc = devctl(fd, FIDO_DCMD_TRANSACTION, &reply, sizeof reply, NULL);
    close(fd);

    if (rc != 0 || reply.status != FIDO_OK || reply.command != CTAPHID_INIT ||
        reply.length != 17 || memcmp(reply.data, nonce, sizeof nonce) != 0 ||
        memcmp(reply.data + 12, version, sizeof version) != 0)
        return 1;
    puts("PASS: Software key replied with version 0.1.0.");
    return 0;
}
