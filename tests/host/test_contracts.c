/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "hidlink_proto.h"
#include "ctaphid.h"
#include "fido_dev.h"
#include <stdio.h>
#include <string.h>

int main(void)
{
    const uint8_t data[] = {0x80, 0xff, 0x10};
    const uint8_t expected[] = {0x02, 0x00, 0x03, 0x80, 0xff, 0x10, 0x6e};
    uint8_t frame[sizeof expected];
    if (hidlink_encode(frame, sizeof frame, HIDLINK_INPUT, data, sizeof data) != sizeof frame ||
        memcmp(frame, expected, sizeof frame) != 0 ||
        hidlink_encode(frame, sizeof frame - 1, HIDLINK_INPUT, data, sizeof data) != 0 ||
        hidlink_encode(frame, sizeof frame, HIDLINK_INPUT, data, 0) != 0)
        return 1;
    _Static_assert(CTAPHID_MAX_MESSAGE == 7609, "message capacity");
    _Static_assert(sizeof(struct fido_transaction) == 7628, "transaction layout");
    _Static_assert(sizeof(struct fido_info) == 16, "info layout");
    _Static_assert((uint32_t)FIDO_DCMD_INFO == UINT32_C(0x401005e0) &&
                   (uint32_t)FIDO_DCMD_TRANSACTION == UINT32_C(0xddcc05e1) &&
                   (uint32_t)FIDO_DCMD_CANCEL == UINT32_C(0x000005e2), "device command ABI");
    _Static_assert(FIDO_DCMD_INFO != FIDO_DCMD_TRANSACTION &&
                   FIDO_DCMD_CANCEL != FIDO_DCMD_TRANSACTION &&
                   FIDO_DCMD_INFO != FIDO_DCMD_CANCEL, "unique commands");
    puts("PASS host: link vector, length limits and device layout");
    return 0;
}
