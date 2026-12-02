/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include <errno.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <sys/hiddi.h>
#include <sys/hidut.h>

static sem_t received;

static void inserted(struct hidd_connection *connection, hidd_device_instance_t *device)
{
    struct hidd_collection **collections;
    uint16_t count;
    if (hidd_get_collections(device, NULL, &collections, &count) != EOK)
        return;
    for (uint16_t i = 0; i < count; ++i) {
        uint16_t page, usage, size;
        struct hidd_report_instance *instance;
        struct hidd_report *input;
        if (hidd_collection_usage(collections[i], &page, &usage) == EOK &&
            page == 0xf1d0 && usage == 1 &&
            hidd_get_report_instance(collections[i], 0, HID_INPUT_REPORT, &instance) == EOK &&
            hidd_report_len(instance, &size) == EOK && size == 64 &&
            hidd_report_attach(connection, device, instance, 0, 0, &input) == EOK)
            puts("READY page=f1d0 usage=0001 bytes=64");
    }
}

static void input_report(struct hidd_connection *connection, struct hidd_report *report,
                         void *data, uint32_t size, uint32_t flags, void *user)
{
    (void)connection;
    (void)report;
    (void)flags;
    (void)user;
    if (size != 64)
        return;
    printf("RECEIVED ");
    for (uint32_t i = 0; i < size; ++i)
        printf("%02x", ((const uint8_t *)data)[i]);
    putchar('\n');
    sem_post(&received);
}

int main(void)
{
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (sem_init(&received, 0, 0) != 0)
        return 1;
    hidd_device_ident_t filter = {
        HIDD_CONNECT_WILDCARD, HIDD_CONNECT_WILDCARD, HIDD_CONNECT_WILDCARD
    };
    hidd_funcs_t funcs = { .nentries = _HIDDI_NFUNCS, .insertion = inserted, .report = input_report };
    hidd_connect_parm_t params = {
        .vhid = HID_VERSION, .vhidd = HIDD_VERSION, .device_ident = &filter,
        .funcs = &funcs, .connect_wait = 3
    };
    struct hidd_connection *connection;
    int rc = hidd_connect(&params, &connection);
    if (rc != EOK) {
        fprintf(stderr, "Client connect returned %d\n", rc);
        return 1;
    }
    struct timespec until;
    clock_gettime(CLOCK_MONOTONIC, &until);
    until.tv_sec += 20;
    do {
        rc = sem_timedwait_monotonic(&received, &until);
    } while (rc != 0 && errno == EINTR);
    hidd_disconnect(connection);
    sem_destroy(&received);
    if (rc != 0)
        fputs("FAIL T0: no input report\n", stderr);
    return rc != 0;
}
