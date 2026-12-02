/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef KEYGATE_FIDO_DEV_H
#define KEYGATE_FIDO_DEV_H

#include <stdint.h>

#define FIDO_DEVICE_PATH "/dev/fido/0"
enum { FIDO_ABI_VERSION = 1, FIDO_MAX_PAYLOAD = 7609 };
enum fido_event_code { FIDO_INSERT = 1, FIDO_REMOVE = 2 };
enum fido_status {
    FIDO_OK, FIDO_BAD_REQUEST, FIDO_BUSY, FIDO_TIMEOUT, FIDO_CANCELLED,
    FIDO_REMOVED, FIDO_PROTOCOL_ERROR, FIDO_IO_ERROR
};

struct fido_info {
    uint32_t abi_version, generation;
    uint16_t usage_page, usage, report_bytes;
    uint8_t present, reserved;
};
struct fido_event {
    uint32_t code, generation;
};
struct fido_transaction {
    uint32_t cid, timeout_ms;
    uint16_t length, status;
    uint8_t command, wire_error, reserved[2];
    uint8_t data[FIDO_MAX_PAYLOAD];
    uint8_t padding[3];
};

#ifdef __QNXNTO__
#include <devctl.h>
#define FIDO_DCMD_INFO        __DIOF(_DCMD_MISC, 0xe0, struct fido_info)
#define FIDO_DCMD_TRANSACTION __DIOTF(_DCMD_MISC, 0xe1, struct fido_transaction)
#define FIDO_DCMD_CANCEL      __DION(_DCMD_MISC, 0xe2)
#else
/* Numeric guest ABI for portable contract and transport tests. */
#define FIDO_DCMD_INFO        UINT32_C(0x401005e0)
#define FIDO_DCMD_TRANSACTION UINT32_C(0xddcc05e1)
#define FIDO_DCMD_CANCEL      UINT32_C(0x000005e2)
#endif
#endif
