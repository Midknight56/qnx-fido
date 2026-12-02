/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "fido_dev.h"
#include <fido.h>
#include <stdio.h>

int main(void)
{
    int result = 1;
    fido_dev_t *device;
    fido_cbor_info_t *info;
    int rc;

    fido_init(FIDO_DISABLE_U2F_FALLBACK);
    device = fido_dev_new();
    info = fido_cbor_info_new();
    if (!device || !info) {
        fputs("Could not allocate key query\n", stderr);
        goto done;
    }
    fido_dev_set_timeout(device, 2000);
    rc = fido_dev_open(device, FIDO_DEVICE_PATH);
    if (rc != FIDO_OK) {
        fprintf(stderr, "Open %s: %s\n", FIDO_DEVICE_PATH, fido_strerr(rc));
        goto done;
    }
    rc = fido_dev_get_cbor_info(device, info);
    fido_dev_close(device);
    if (rc != FIDO_OK || !fido_cbor_info_versions_len(info)) {
        fprintf(stderr, "GetInfo: %s\n", rc == FIDO_OK ? "no versions" : fido_strerr(rc));
        goto done;
    }
    char *const *versions = fido_cbor_info_versions_ptr(info);
    for (size_t n = 0; n < fido_cbor_info_versions_len(info); ++n)
        printf("Version %s\n", versions[n]);
    result = 0;

done:
    fido_cbor_info_free(&info);
    fido_dev_free(&device);
    return result;
}
