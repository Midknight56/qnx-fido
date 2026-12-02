/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef KEYGATE_HIDLINK_PROTO_H
#define KEYGATE_HIDLINK_PROTO_H

#include <stdint.h>
#include <stddef.h>
#include <string.h>

enum hidlink_type {
    HIDLINK_DESCRIPTOR = 1, HIDLINK_INPUT = 2, HIDLINK_OUTPUT = 3,
    HIDLINK_HEARTBEAT = 4
};
enum {
    HIDLINK_HEADER = 3, HIDLINK_OVERHEAD = 4,
    HIDLINK_MAX_DESCRIPTOR = 1024, HIDLINK_REPORT_BYTES = 64
};

/* The foundation accepts this descriptor with two 64 byte reports and no report ID. */
static const uint8_t hidlink_fido_descriptor[] = {
    0x06, 0xd0, 0xf1, 0x09, 0x01, 0xa1, 0x01, 0x09, 0x20, 0x15, 0x00,
    0x26, 0xff, 0x00, 0x75, 0x08, 0x95, 0x40, 0x81, 0x02, 0x09, 0x21,
    0x95, 0x40, 0x91, 0x02, 0xc0
};

/* XOR of all bytes including the trailing check byte is zero. */
static inline uint8_t hidlink_xor(const uint8_t *data, size_t len)
{
    uint8_t value = 0;
    for (size_t i = 0; i < len; ++i)
        value ^= data[i];
    return value;
}

/* Report payloads are opaque. The active descriptor fixes their exact size. */
static inline int hidlink_valid_size(uint8_t type, size_t len)
{
    if (type == HIDLINK_HEARTBEAT)
        return len == 0;
    if (type == HIDLINK_DESCRIPTOR)
        return len > 0 && len <= HIDLINK_MAX_DESCRIPTOR;
    return (type == HIDLINK_INPUT || type == HIDLINK_OUTPUT) &&
           len > 0 && len <= HIDLINK_REPORT_BYTES;
}

/* Writes type, a big endian byte count, payload and check. Returns 0 on error. */
static inline size_t hidlink_encode(uint8_t *out, size_t capacity, uint8_t type,
                                    const uint8_t *payload, size_t len)
{
    if (!out || (len && !payload) || !hidlink_valid_size(type, len) || capacity < len + HIDLINK_OVERHEAD)
        return 0;
    out[0] = type;
    out[1] = (uint8_t)(len >> 8);
    out[2] = (uint8_t)len;
    if (len)
        memcpy(out + HIDLINK_HEADER, payload, len);
    out[len + HIDLINK_HEADER] = hidlink_xor(out, len + HIDLINK_HEADER);
    return len + HIDLINK_OVERHEAD;
}
#endif
