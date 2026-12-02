/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "ctaphid.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #condition); \
        exit(EXIT_FAILURE); \
    } \
} while (0)

static const uint32_t cid = 0x12345678;
static const uint32_t other_cid = 0x12345679;

static void check_padding(const uint8_t *report, size_t start)
{
    for (size_t i = start; i < CTAPHID_REPORT_BYTES; ++i)
        CHECK(report[i] == 0);
}

static void send_report(const uint8_t report[CTAPHID_REPORT_BYTES])
{
    CHECK(fwrite(report, 1, CTAPHID_REPORT_BYTES, stdout) == CTAPHID_REPORT_BYTES);
    CHECK(fflush(stdout) == 0);
}

static void read_report(uint8_t report[CTAPHID_REPORT_BYTES])
{
    CHECK(fread(report, 1, CTAPHID_REPORT_BYTES, stdin) == CTAPHID_REPORT_BYTES);
}

static void test_exchange(void)
{
    static const uint8_t nonce[] = {0, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    static const uint8_t init_request[] = {
        0xff, 0xff, 0xff, 0xff, 0x86, 0, 8, 0, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77
    };
    static const uint8_t init_reply[] = {0xff, 0xff, 0xff, 0xff, 0x86, 0, 17};
    static const uint8_t ping_header[] = {0, 0, 0, 1, 0x81, 4, 0};
    struct ctaphid_channel channel = {0};
    uint8_t report[CTAPHID_REPORT_BYTES];
    uint8_t data[1024];

    memset(report, 0xa5, sizeof report);
    CHECK(ctaphid_build_init(report, CTAPHID_BROADCAST, CTAPHID_INIT,
                            sizeof nonce, nonce) == 0);
    CHECK(memcmp(report, init_request, sizeof init_request) == 0);
    check_padding(report, sizeof init_request);
    send_report(report);
    read_report(report);
    CHECK(memcmp(report, init_reply, sizeof init_reply) == 0);
    ctaphid_begin(&channel, CTAPHID_BROADCAST, 10000);
    CHECK(ctaphid_feed(&channel, report, 1) == CTAPHID_COMPLETE);
    CHECK(channel.rx.cid == CTAPHID_BROADCAST);
    CHECK(channel.rx.command == CTAPHID_INIT && channel.rx.length == 17);
    CHECK(memcmp(channel.rx.payload, nonce, sizeof nonce) == 0);
    const uint8_t *assigned = channel.rx.payload + sizeof nonce;
    uint32_t allocated = ((uint32_t)assigned[0] << 24) | ((uint32_t)assigned[1] << 16)
                       | ((uint32_t)assigned[2] << 8) | assigned[3];
    CHECK(allocated == 1);
    CHECK(channel.phase == CTAPHID_IDLE);
    fprintf(stderr, "PASS INIT. Nonce matches. Channel %u allocated.\n", (unsigned)allocated);

    for (size_t i = 0; i < sizeof data; ++i)
        data[i] = (uint8_t)i;
    CHECK(ctaphid_build_init(report, allocated, CTAPHID_PING, sizeof data, data) == 0);
    CHECK(memcmp(report, ping_header, sizeof ping_header) == 0);
    CHECK(memcmp(report + 7, data, 57) == 0);
    send_report(report);
    for (uint8_t seq = 0; seq < 17; ++seq) {
        size_t offset = 57 + (size_t)seq * 59;
        size_t part = seq == 16 ? 23 : 59;
        CHECK(ctaphid_build_cont(report, allocated, seq, data + offset, part) == 0);
        CHECK(memcmp(report, ping_header, 4) == 0 && report[4] == seq);
        CHECK(memcmp(report + 5, data + offset, part) == 0);
        check_padding(report, 5 + part);
        send_report(report);
    }
    ctaphid_begin(&channel, allocated, 10000);
    read_report(report);
    CHECK(memcmp(report, ping_header, sizeof ping_header) == 0);
    CHECK(ctaphid_feed(&channel, report, 2) == CTAPHID_MORE);
    for (uint8_t seq = 0; seq < 17; ++seq) {
        read_report(report);
        CHECK(memcmp(report, ping_header, 4) == 0 && report[4] == seq);
        CHECK(ctaphid_feed(&channel, report, 3 + seq) ==
              (seq == 16 ? CTAPHID_COMPLETE : CTAPHID_MORE));
    }
    check_padding(report, 28);
    CHECK(channel.rx.cid == allocated && channel.rx.command == CTAPHID_PING);
    CHECK(channel.rx.length == sizeof data && channel.rx.used == sizeof data);
    CHECK(memcmp(channel.rx.payload, data, sizeof data) == 0);
    fputs("PASS PING. All 1024 bytes match over 18 packets each way.\n", stderr);
}

static void test_lengths(void)
{
    struct ctaphid_channel channel = {0};
    uint8_t data[CTAPHID_MAX_MESSAGE];
    uint8_t report[CTAPHID_REPORT_BYTES];
    const uint8_t too_long[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0x81, 0x1d, 0xba};

    for (size_t i = 0; i < sizeof data; ++i)
        data[i] = (uint8_t)(i ^ (i >> 8));
    CHECK(sizeof data == 7609);
    CHECK(ctaphid_build_init(report, cid, CTAPHID_PING, sizeof data + 1, data)
          == -CTAPHID_INVALID_LEN);
    CHECK(ctaphid_build_init(report, cid, CTAPHID_PING, SIZE_MAX, data)
          == -CTAPHID_INVALID_LEN);
    CHECK(ctaphid_build_init(report, cid, 0x81, 0, NULL) == -CTAPHID_INVALID_CMD);
    CHECK(ctaphid_build_init(report, cid, CTAPHID_PING, 1, NULL) == -CTAPHID_INVALID_PAR);
    CHECK(ctaphid_build_cont(report, cid, 0, data, 0) == -CTAPHID_INVALID_LEN);
    CHECK(ctaphid_build_cont(report, cid, 0, data, 60) == -CTAPHID_INVALID_LEN);
    CHECK(ctaphid_build_cont(report, cid, 0, NULL, 1) == -CTAPHID_INVALID_PAR);
    CHECK(ctaphid_build_cont(report, cid, 128, data, 1) == -CTAPHID_INVALID_SEQ);
    ctaphid_begin(&channel, cid, 10000);
    CHECK(ctaphid_feed(&channel, too_long, 1) == -CTAPHID_INVALID_LEN);
    CHECK(channel.phase == CTAPHID_IDLE);

    CHECK(ctaphid_build_init(report, cid, CTAPHID_PING, sizeof data, data) == 0);
    CHECK(report[5] == 0x1d && report[6] == 0xb9);
    ctaphid_begin(&channel, cid, 10000);
    CHECK(ctaphid_feed(&channel, report, 1) == CTAPHID_MORE);
    for (uint8_t seq = 0; seq < 128; ++seq) {
        CHECK(ctaphid_build_cont(report, cid, seq, data + 57 + (size_t)seq * 59, 59) == 0);
        CHECK(report[4] == seq);
        CHECK(ctaphid_feed(&channel, report, 2 + seq) ==
              (seq == 127 ? CTAPHID_COMPLETE : CTAPHID_MORE));
    }
    CHECK(channel.rx.length == sizeof data && channel.rx.used == sizeof data);
    CHECK(memcmp(channel.rx.payload, data, sizeof data) == 0);

    CHECK(ctaphid_build_init(report, cid, CTAPHID_PING, 57, data) == 0);
    ctaphid_begin(&channel, cid, 10000);
    CHECK(ctaphid_feed(&channel, report, 1) == CTAPHID_COMPLETE);
    CHECK(channel.rx.used == 57);
    CHECK(ctaphid_build_init(report, cid, CTAPHID_PING, 0, NULL) == 0);
    check_padding(report, 7);
    ctaphid_begin(&channel, cid, 10000);
    CHECK(ctaphid_feed(&channel, report, 1) == CTAPHID_COMPLETE);
    CHECK(channel.rx.length == 0 && channel.rx.used == 0);
    fputs("PASS Lengths and padding. Maximum 7609 bytes through sequence 127.\n", stderr);
}

static void check_retry(struct ctaphid_channel *channel)
{
    const uint8_t retry[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0x81, 0, 1, 0xbb};
    ctaphid_begin(channel, cid, 10000);
    CHECK(ctaphid_feed(channel, retry, 1) == CTAPHID_COMPLETE);
    CHECK(channel->rx.command == CTAPHID_PING && channel->rx.length == 1);
    CHECK(channel->rx.payload[0] == 0xbb);
}

static void test_interleaved(void)
{
    struct ctaphid_channel first = {0}, second = {0};
    const uint8_t start[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0x81, 0, 58};
    const uint8_t foreign[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x79, 0x81, 0, 1, 0xcc};
    const uint8_t foreign_cont[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x79, 0, 0xcc};
    const uint8_t wrong[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 1, 0xaa};
    const uint8_t right[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0, 0xdd};

    ctaphid_begin(&first, cid, 10000);
    ctaphid_begin(&second, other_cid, 10000);
    CHECK(ctaphid_feed(&first, start, 1) == CTAPHID_MORE);
    CHECK(ctaphid_feed(&second, start, 1) == CTAPHID_IGNORE);
    CHECK(ctaphid_feed(&first, foreign, 2) == CTAPHID_IGNORE);
    CHECK(ctaphid_feed(&second, foreign, 2) == CTAPHID_COMPLETE);
    CHECK(second.rx.payload[0] == 0xcc);
    CHECK(ctaphid_feed(&first, foreign_cont, 3) == CTAPHID_IGNORE);
    CHECK(ctaphid_feed(&first, right, 4) == CTAPHID_COMPLETE);
    CHECK(first.rx.used == 58 && first.rx.payload[57] == 0xdd);

    ctaphid_begin(&first, cid, 10000);
    CHECK(ctaphid_feed(&first, right, 0) == CTAPHID_IGNORE);
    CHECK(ctaphid_feed(&first, start, 1) == CTAPHID_MORE);
    CHECK(ctaphid_feed(&first, wrong, 2) == -CTAPHID_INVALID_SEQ);
    CHECK(first.phase == CTAPHID_IDLE);
    CHECK(ctaphid_feed(&first, right, 3) == CTAPHID_IGNORE);
    check_retry(&first);
    fputs("PASS Interleaved channels and retry after a bad sequence.\n", stderr);
}

static void test_control(void)
{
    struct ctaphid_channel channel = {0};
    const uint8_t keepalive[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0xbb, 0, 1, 2};
    const uint8_t error[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0xbf, 0, 1, 6};
    const uint8_t bad_keepalive[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0xbb, 0, 2};
    const uint8_t bad_error[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0xbf, 0, 0};
    const uint8_t cancel[] = {0x12, 0x34, 0x56, 0x78, 0x91, 0, 0};
    const uint8_t cancelled[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0x90, 0, 1, 0x2d};
    uint8_t report[CTAPHID_REPORT_BYTES];

    ctaphid_begin(&channel, cid, 100);
    CHECK(ctaphid_feed(&channel, keepalive, 90) == CTAPHID_COMPLETE);
    CHECK(channel.rx.command == CTAPHID_KEEPALIVE && channel.rx.length == 1);
    CHECK(channel.rx.payload[0] == 2);
    CHECK(channel.phase == CTAPHID_WAIT_REPLY);
    CHECK(channel.transaction_deadline_ms == 100);
    memset(report, 0xa5, sizeof report);
    CHECK(ctaphid_build_init(report, cid, CTAPHID_CANCEL, 0, NULL) == 0);
    CHECK(memcmp(report, cancel, sizeof cancel) == 0);
    check_padding(report, sizeof cancel);
    CHECK(ctaphid_feed(&channel, cancelled, 91) == CTAPHID_COMPLETE);
    CHECK(channel.rx.command == CTAPHID_CBOR && channel.rx.length == 1);
    CHECK(channel.rx.payload[0] == 0x2d && channel.phase == CTAPHID_IDLE);

    ctaphid_begin(&channel, cid, 100);
    CHECK(ctaphid_feed(&channel, error, 90) == CTAPHID_COMPLETE);
    CHECK(channel.rx.command == CTAPHID_ERROR && channel.rx.length == 1);
    CHECK(channel.rx.payload[0] == CTAPHID_CHANNEL_BUSY && channel.phase == CTAPHID_IDLE);
    ctaphid_begin(&channel, cid, 100);
    CHECK(ctaphid_feed(&channel, bad_error, 90) == -CTAPHID_INVALID_LEN);
    ctaphid_begin(&channel, cid, 100);
    CHECK(ctaphid_feed(&channel, bad_keepalive, 90) == -CTAPHID_INVALID_LEN);

    ctaphid_begin(&channel, cid, 100);
    CHECK(ctaphid_feed(&channel, keepalive, 99) == CTAPHID_COMPLETE);
    CHECK(ctaphid_expire(&channel, 100) == -CTAPHID_MSG_TIMEOUT);
    ctaphid_begin(&channel, cid, 100);
    ctaphid_reset(&channel);
    CHECK(channel.phase == CTAPHID_IDLE);
    CHECK(ctaphid_feed(&channel, cancelled, 99) == CTAPHID_IGNORE);
    check_retry(&channel);
    fputs("PASS Keep alive, cancel, key errors and local reset.\n", stderr);
}

static void test_timeouts(void)
{
    struct ctaphid_channel channel = {0};
    const uint8_t start[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0x81, 0, 117};
    const uint8_t part[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 0};
    const uint8_t last[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x78, 1, 0xaa};
    const uint8_t foreign[CTAPHID_REPORT_BYTES] = {0x12, 0x34, 0x56, 0x79, 0};

    ctaphid_begin(&channel, cid, 100);
    CHECK(ctaphid_expire(&channel, 99) == 0);
    CHECK(ctaphid_feed(&channel, foreign, 100) == CTAPHID_IGNORE);
    CHECK(ctaphid_expire(&channel, 100) == -CTAPHID_MSG_TIMEOUT);
    CHECK(ctaphid_expire(&channel, 100) == 0);
    check_retry(&channel);

    ctaphid_begin(&channel, cid, 10000);
    CHECK(ctaphid_feed(&channel, start, 100) == CTAPHID_MORE);
    CHECK(ctaphid_feed(&channel, part, 3099) == CTAPHID_MORE);
    CHECK(ctaphid_feed(&channel, foreign, 6098) == CTAPHID_IGNORE);
    CHECK(ctaphid_expire(&channel, 6098) == 0);
    CHECK(ctaphid_feed(&channel, last, 6099) == -CTAPHID_MSG_TIMEOUT);
    CHECK(channel.phase == CTAPHID_IDLE);
    check_retry(&channel);

    ctaphid_begin(&channel, cid, 3100);
    CHECK(ctaphid_feed(&channel, start, 100) == CTAPHID_MORE);
    CHECK(ctaphid_feed(&channel, part, 3099) == CTAPHID_MORE);
    CHECK(ctaphid_feed(&channel, last, 3100) == -CTAPHID_MSG_TIMEOUT);
    check_retry(&channel);

    ctaphid_begin(&channel, cid, UINT64_MAX);
    CHECK(ctaphid_feed(&channel, start, UINT64_MAX - 3) == CTAPHID_MORE);
    CHECK(ctaphid_feed(&channel, part, UINT64_MAX - 2) == CTAPHID_MORE);
    CHECK(ctaphid_feed(&channel, last, UINT64_MAX - 1) == CTAPHID_COMPLETE);
    CHECK(channel.rx.payload[116] == 0xaa);
    fputs("PASS Transaction and fragment timeouts with a supplied clock. Retry works.\n", stderr);
}

int main(void)
{
    test_exchange();
    test_lengths();
    test_interleaved();
    test_control();
    test_timeouts();
    return EXIT_SUCCESS;
}
