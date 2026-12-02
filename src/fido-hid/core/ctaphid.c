/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ctaphid.h"

#include <string.h>

enum {
    INIT_HEADER = 7,
    CONT_HEADER = 5,
    INIT_BIT = 0x80
};

static void put_cid(uint8_t *report, uint32_t cid)
{
    report[0] = (uint8_t)(cid >> 24);
    report[1] = (uint8_t)(cid >> 16);
    report[2] = (uint8_t)(cid >> 8);
    report[3] = (uint8_t)cid;
}

static uint32_t get_cid(const uint8_t *report)
{
    return ((uint32_t)report[0] << 24) | ((uint32_t)report[1] << 16)
         | ((uint32_t)report[2] << 8) | report[3];
}

int ctaphid_build_init(uint8_t out[CTAPHID_REPORT_BYTES], uint32_t cid, uint8_t command,
                       size_t length, const uint8_t *first)
{
    if (length > CTAPHID_MAX_MESSAGE)
        return -CTAPHID_INVALID_LEN;
    if (command & INIT_BIT)
        return -CTAPHID_INVALID_CMD;
    if (!out || (length && !first))
        return -CTAPHID_INVALID_PAR;

    size_t count = length < CTAPHID_INIT_DATA ? length : CTAPHID_INIT_DATA;
    if (count)
        memmove(out + INIT_HEADER, first, count);
    memset(out + INIT_HEADER + count, 0, CTAPHID_INIT_DATA - count);
    put_cid(out, cid);
    out[4] = command | INIT_BIT;
    out[5] = (uint8_t)(length >> 8);
    out[6] = (uint8_t)length;
    return 0;
}

int ctaphid_build_cont(uint8_t out[CTAPHID_REPORT_BYTES], uint32_t cid, uint8_t sequence,
                       const uint8_t *part, size_t length)
{
    if (!length || length > CTAPHID_CONT_DATA)
        return -CTAPHID_INVALID_LEN;
    if (sequence & INIT_BIT)
        return -CTAPHID_INVALID_SEQ;
    if (!out || !part)
        return -CTAPHID_INVALID_PAR;

    memmove(out + CONT_HEADER, part, length);
    memset(out + CONT_HEADER + length, 0, CTAPHID_CONT_DATA - length);
    put_cid(out, cid);
    out[4] = sequence;
    return 0;
}

void ctaphid_reset(struct ctaphid_channel *channel)
{
    memset(channel, 0, sizeof *channel);
}

void ctaphid_begin(struct ctaphid_channel *channel, uint32_t cid, uint64_t deadline_ms)
{
    ctaphid_reset(channel);
    channel->cid = cid;
    channel->phase = CTAPHID_WAIT_REPLY;
    channel->transaction_deadline_ms = deadline_ms;
}

static int fail(struct ctaphid_channel *channel, enum ctaphid_error error)
{
    ctaphid_reset(channel);
    return -(int)error;
}

int ctaphid_expire(struct ctaphid_channel *channel, uint64_t now_ms)
{
    if (channel->phase == CTAPHID_IDLE)
        return 0;
    if (now_ms >= channel->transaction_deadline_ms ||
        (channel->phase == CTAPHID_RECEIVING && now_ms >= channel->fragment_deadline_ms))
        return fail(channel, CTAPHID_MSG_TIMEOUT);
    return 0;
}

static int advance(struct ctaphid_channel *channel, uint64_t now_ms)
{
    if (channel->rx.used < channel->rx.length) {
        channel->phase = CTAPHID_RECEIVING;
        /* The transaction deadline also bounds the gap between packets. */
        uint64_t remaining = channel->transaction_deadline_ms - now_ms;
        uint64_t gap = remaining < CTAPHID_FRAGMENT_TIMEOUT_MS
                     ? remaining : CTAPHID_FRAGMENT_TIMEOUT_MS;
        channel->fragment_deadline_ms = now_ms + gap;
        return CTAPHID_MORE;
    }

    channel->fragment_deadline_ms = 0;
    if (channel->rx.command == CTAPHID_KEEPALIVE) {
        channel->phase = CTAPHID_WAIT_REPLY;
    } else {
        channel->phase = CTAPHID_IDLE;
        channel->transaction_deadline_ms = 0;
    }
    return CTAPHID_COMPLETE;
}

static int feed_init(struct ctaphid_channel *channel, const uint8_t *report, uint64_t now_ms)
{
    uint8_t command = report[4] & (INIT_BIT - 1);
    uint16_t length = ((uint16_t)report[5] << 8) | report[6];
    if (length > CTAPHID_MAX_MESSAGE ||
        ((command == CTAPHID_KEEPALIVE || command == CTAPHID_ERROR) && length != 1))
        return fail(channel, CTAPHID_INVALID_LEN);
    if (channel->phase == CTAPHID_RECEIVING)
        return fail(channel, CTAPHID_INVALID_SEQ);

    struct ctaphid_reassembler *rx = &channel->rx;
    rx->cid = channel->cid;
    rx->command = command;
    rx->length = length;
    rx->used = length < CTAPHID_INIT_DATA ? length : CTAPHID_INIT_DATA;
    rx->next_sequence = 0;
    memcpy(rx->payload, report + INIT_HEADER, rx->used);
    return advance(channel, now_ms);
}

static int feed_cont(struct ctaphid_channel *channel, const uint8_t *report, uint64_t now_ms)
{
    if (channel->phase != CTAPHID_RECEIVING)
        return CTAPHID_IGNORE;

    struct ctaphid_reassembler *rx = &channel->rx;
    if (report[4] != rx->next_sequence)
        return fail(channel, CTAPHID_INVALID_SEQ);

    size_t remaining = rx->length - rx->used;
    size_t count = remaining < CTAPHID_CONT_DATA ? remaining : CTAPHID_CONT_DATA;
    memcpy(rx->payload + rx->used, report + CONT_HEADER, count);
    rx->used += (uint16_t)count;
    ++rx->next_sequence;
    return advance(channel, now_ms);
}

int ctaphid_feed(struct ctaphid_channel *channel, const uint8_t report[CTAPHID_REPORT_BYTES],
                 uint64_t now_ms)
{
    if (channel->phase == CTAPHID_IDLE || get_cid(report) != channel->cid)
        return CTAPHID_IGNORE;
    int expired = ctaphid_expire(channel, now_ms);
    if (expired)
        return expired;
    if (report[4] & INIT_BIT)
        return feed_init(channel, report, now_ms);
    return feed_cont(channel, report, now_ms);
}
