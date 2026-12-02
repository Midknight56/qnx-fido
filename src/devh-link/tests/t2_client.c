/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "hidlink_proto.h"
#include <errno.h>
#include <semaphore.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/hiddi.h>
#include <sys/hidut.h>

static const unsigned expected[] = {10000, 1, 0, 0, 0, 0, 1, 1};
static sem_t removal;
static unsigned generation, seen;
static hidd_device_instance_t *active;
static struct hidd_report *input, *output;

static void fail(const char *step, int rc)
{
    fprintf(stderr, "FAIL T2: %s (%d) at device %u, report %u\n", step, rc, generation, seen);
    _Exit(1);
}

static void attach(struct hidd_connection *connection, hidd_device_instance_t *device,
                   struct hidd_collection *collection, uint16_t type, struct hidd_report **report)
{
    struct hidd_report_instance *instance;
    uint16_t size;
    int rc = hidd_get_report_instance(collection, 0, type, &instance);
    if (rc == EOK)
        rc = hidd_report_len(instance, &size);
    if (rc == EOK && size != HIDLINK_REPORT_BYTES)
        rc = EINVAL;
    if (rc == EOK)
        rc = hidd_report_attach(connection, device, instance, 0, 0, report);
    if (rc != EOK)
        fail("attach report", rc);
}

static void inserted(struct hidd_connection *connection, hidd_device_instance_t *device)
{
    struct hidd_collection **collections;
    uint16_t count;
    if (hidd_get_collections(device, NULL, &collections, &count) != EOK)
        return;
    for (uint16_t i = 0; i < count; ++i) {
        uint16_t page, usage;
        if (hidd_collection_usage(collections[i], &page, &usage) != EOK ||
            page != 0xf1d0 || usage != 1)
            continue;
        if (active || generation == sizeof expected / sizeof expected[0])
            fail("unexpected device insertion", EINVAL);
        ++generation;
        seen = 0;
        attach(connection, device, collections[i], HID_OUTPUT_REPORT, &output);
        attach(connection, device, collections[i], HID_INPUT_REPORT, &input);
        active = device;
        printf("READY %u\n", generation);
    }
}

static void removed(struct hidd_connection *connection, hidd_device_instance_t *device)
{
    if (device != active)
        return;
    if (seen != expected[generation - 1])
        fail("device removed with wrong report count", EINVAL);
    hidd_reports_detach(connection, device);
    active = NULL;
    sem_post(&removal);
}

static void received(struct hidd_connection *connection, struct hidd_report *report, void *data,
                     uint32_t size, uint32_t flags, void *user)
{
    (void)connection;
    (void)user;
    if (!active || report != input || size != HIDLINK_REPORT_BYTES ||
        (flags & HIDD_REPORT_BUFFER_OVERFLOW) || seen >= expected[generation - 1])
        fail("unexpected input report", EINVAL);
    const uint8_t *bytes = data;
    uint8_t reply[HIDLINK_REPORT_BYTES];
    for (unsigned i = 0; i < size; ++i) {
        uint8_t want = (uint8_t)((seen >> (8 * (i % 2))) + 17 * i + generation);
        if (bytes[i] != want)
            fail("input byte differs", EINVAL);
        reply[i] = (uint8_t)~want;
    }
    int rc = hidd_send_report(output, reply);
    if (rc != EOK)
        fail("write output report", rc);
    ++seen;
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (sem_init(&removal, 0, 0) == -1)
        fail("start removal wait", errno);
    hidd_device_ident_t filter = {
        HIDD_CONNECT_WILDCARD, HIDD_CONNECT_WILDCARD, HIDD_CONNECT_WILDCARD
    };
    hidd_funcs_t funcs = {
        .nentries = _HIDDI_NFUNCS, .insertion = inserted, .removal = removed, .report = received
    };
    hidd_connect_parm_t params = {
        .vhid = HID_VERSION, .vhidd = HIDD_VERSION, .device_ident = &filter,
        .funcs = &funcs, .connect_wait = 3
    };
    struct hidd_connection *connection;
    int rc = hidd_connect(&params, &connection);
    if (rc != EOK)
        fail("connect client", rc);
    puts("WAITING");
    for (unsigned i = 1; i <= sizeof expected / sizeof expected[0]; ++i) {
        do {
            rc = sem_wait(&removal);
        } while (rc == -1 && errno == EINTR);
        if (rc != 0)
            fail("wait for removal", errno);
        printf("REMOVED %u\n", i);
    }
    hidd_disconnect(connection);
    sem_destroy(&removal);
    puts("PASS T2: guest checked every input byte and woke on each removal");
    return 0;
}
