/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef KEYGATE_CTAPHID_H
#define KEYGATE_CTAPHID_H

#include <stdint.h>
#include <stddef.h>

#define CTAPHID_BROADCAST UINT32_MAX
enum {
    CTAPHID_REPORT_BYTES = 64, CTAPHID_INIT_DATA = 57, CTAPHID_CONT_DATA = 59,
    CTAPHID_MAX_MESSAGE = CTAPHID_INIT_DATA + 128 * CTAPHID_CONT_DATA,
    CTAPHID_FRAGMENT_TIMEOUT_MS = 3000, CTAPHID_DEFAULT_TIMEOUT_MS = 30000
};
enum ctaphid_command {
    CTAPHID_PING = 0x01, CTAPHID_MSG = 0x03, CTAPHID_INIT = 0x06, CTAPHID_WINK = 0x08,
    CTAPHID_CBOR = 0x10, CTAPHID_CANCEL = 0x11, CTAPHID_KEEPALIVE = 0x3b, CTAPHID_ERROR = 0x3f
};
enum ctaphid_error {
    CTAPHID_INVALID_CMD = 0x01, CTAPHID_INVALID_PAR = 0x02, CTAPHID_INVALID_LEN = 0x03,
    CTAPHID_INVALID_SEQ = 0x04, CTAPHID_MSG_TIMEOUT = 0x05, CTAPHID_CHANNEL_BUSY = 0x06,
    CTAPHID_LOCK_REQUIRED = 0x0a, CTAPHID_INVALID_CHANNEL = 0x0b, CTAPHID_OTHER = 0x7f
};
enum ctaphid_progress { CTAPHID_MORE, CTAPHID_COMPLETE, CTAPHID_IGNORE };
enum ctaphid_phase { CTAPHID_IDLE, CTAPHID_WAIT_REPLY, CTAPHID_RECEIVING };

struct ctaphid_reassembler {
    uint32_t cid;
    uint16_t length, used;
    uint8_t command, next_sequence;
    uint8_t payload[CTAPHID_MAX_MESSAGE];
};
struct ctaphid_channel {
    uint32_t cid;
    enum ctaphid_phase phase;
    uint64_t transaction_deadline_ms, fragment_deadline_ms;
    struct ctaphid_reassembler rx;
};

/* Builders zero the unused bytes and return 0 or a negative ctaphid_error.
 * init reads min(length, 57) bytes. cont reads 1 to 59 bytes. Sequence starts at 0.
 * Commands are the seven bit values above. Channel numbers use host byte order. */
int ctaphid_build_init(uint8_t out[CTAPHID_REPORT_BYTES], uint32_t cid, uint8_t command,
                       size_t length, const uint8_t *first);
int ctaphid_build_cont(uint8_t out[CTAPHID_REPORT_BYTES], uint32_t cid, uint8_t sequence,
                       const uint8_t *part, size_t length);

/* Zero initialize before use. begin sets the expected CID and absolute monotonic deadline.
 * feed returns ctaphid_progress or a negative ctaphid_error. COMPLETE exposes rx.
 * KEEPALIVE completes a side message and leaves the transaction waiting for its reply.
 * ERROR exposes its wire payload. Other channel IDs return IGNORE without consuming state.
 * expire returns 0 or -CTAPHID_MSG_TIMEOUT and resets on expiry. reset ends local state. */
void ctaphid_begin(struct ctaphid_channel *channel, uint32_t cid, uint64_t deadline_ms);
int ctaphid_feed(struct ctaphid_channel *channel, const uint8_t report[CTAPHID_REPORT_BYTES],
                 uint64_t now_ms);
int ctaphid_expire(struct ctaphid_channel *channel, uint64_t now_ms);
void ctaphid_reset(struct ctaphid_channel *channel);
#endif
