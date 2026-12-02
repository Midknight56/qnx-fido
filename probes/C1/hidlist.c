#include <errno.h>
#include <semaphore.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include <sys/hiddi.h>
#include <sys/hidut.h>

enum { REPORT_BYTES = 64, INPUT_COUNT = 3 };
static sem_t inputs_ready;

static int attach(struct hidd_connection *conn, hidd_device_instance_t *device,
                  struct hidd_collection *collection, uint16_t type,
                  struct hidd_report **report)
{
    struct hidd_report_instance *instance;
    uint16_t bytes;
    int rc = hidd_get_report_instance(collection, 0, type, &instance);
    if (rc == EOK)
        rc = hidd_report_len(instance, &bytes);
    if (rc == EOK && bytes != REPORT_BYTES) {
        fprintf(stderr, "Report type=%u has length %u\n", type, bytes);
        return EINVAL;
    }
    if (rc == EOK)
        rc = hidd_report_attach(conn, device, instance, 0, 0, report);
    if (rc != EOK)
        fprintf(stderr, "Attach report type=%u: %s (%d)\n", type, strerror(rc), rc);
    return rc;
}

static void list_collections(struct hidd_connection *conn, hidd_device_instance_t *device,
                             struct hidd_collection *parent)
{
    struct hidd_collection **collections;
    uint16_t count;
    if (hidd_get_collections(parent ? NULL : device, parent, &collections, &count) != EOK)
        return;

    for (uint16_t i = 0; i < count; ++i) {
        struct hidd_collection *collection = collections[i];
        uint16_t page, usage;
        if (hidd_collection_usage(collection, &page, &usage) == EOK) {
            printf("Collection page=0x%04X usage=0x%04X\n", page, usage);
            if (page == HIDD_PAGE_FIDO_ALLIANCE &&
                usage == HIDD_USAGE_FIDO_U2F_AUTHENTICATOR_DEVICE) {
                struct hidd_report *input, *output;
                attach(conn, device, collection, HID_INPUT_REPORT, &input);
                if (attach(conn, device, collection, HID_OUTPUT_REPORT, &output) == EOK) {
                    uint8_t data[REPORT_BYTES];
                    for (unsigned j = 0; j < sizeof(data); ++j)
                        data[j] = j;
                    int rc = hidd_send_report(output, data);
                    if (rc == EOK)
                        printf("Sent output len=%zu\n", sizeof(data));
                    else
                        fprintf(stderr, "hidd_send_report: %s (%d)\n", strerror(rc), rc);
                }
            }
        }
        list_collections(conn, device, collection);
    }
}

static void inserted(struct hidd_connection *conn, hidd_device_instance_t *device)
{
    printf("Device %u vendor=0x%04X product=0x%04X version=0x%04X\n", device->devno,
           device->device_ident.vendor_id, device->device_ident.product_id,
           device->device_ident.version);
    list_collections(conn, device, NULL);
}

static void received(struct hidd_connection *conn, struct hidd_report *report, void *data,
                     uint32_t size, uint32_t flags, void *user)
{
    (void)conn;
    (void)report;
    (void)flags;
    (void)user;
    static unsigned count;
    printf("Input len=%u data=", size);
    const uint8_t *bytes = data;
    for (uint32_t i = 0; i < size; ++i)
        printf("%02x", bytes[i]);
    putchar('\n');
    if (++count == INPUT_COUNT)
        sem_post(&inputs_ready);
}

int main(int argc, char **argv)
{
    if (argc > 2) {
        fprintf(stderr, "usage: %s [server path]\n", argv[0]);
        return EXIT_FAILURE;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);
    if (sem_init(&inputs_ready, 0, 0) != 0) {
        perror("sem_init");
        return EXIT_FAILURE;
    }
    hidd_device_ident_t filter = {
        HIDD_CONNECT_WILDCARD, HIDD_CONNECT_WILDCARD, HIDD_CONNECT_WILDCARD
    };
    hidd_funcs_t funcs = { .nentries = _HIDDI_NFUNCS, .insertion = inserted, .report = received };
    hidd_connect_parm_t params = {
        .path = argc == 2 ? argv[1] : NULL,
        .vhid = HID_VERSION, .vhidd = HIDD_VERSION, .device_ident = &filter,
        .funcs = &funcs, .connect_wait = 3
    };
    struct hidd_connection *conn;
    int rc = hidd_connect(&params, &conn);
    if (rc != EOK) {
        fprintf(stderr, "hidd_connect: %s (%d)\n", strerror(rc), rc);
        sem_destroy(&inputs_ready);
        return EXIT_FAILURE;
    }

    struct timespec deadline;
    clock_gettime(CLOCK_MONOTONIC, &deadline);
    deadline.tv_sec += 6;
    do {
        rc = sem_timedwait_monotonic(&inputs_ready, &deadline);
    } while (rc == -1 && errno == EINTR);
    if (rc != 0)
        fprintf(stderr, "Need three input reports: %s\n", strerror(errno));
    hidd_disconnect(conn);
    sem_destroy(&inputs_ready);
    return rc == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
