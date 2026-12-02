/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef KEYGATE_CREDENTIAL_H
#define KEYGATE_CREDENTIAL_H

#include <stddef.h>
#include <stdint.h>

#define KEYGATE_ID_MAX 1023
#define KEYGATE_PUBLIC_KEY_SIZE 64

struct keygate_credential {
    uint32_t counter;
    size_t id_size;
    unsigned char public_key[KEYGATE_PUBLIC_KEY_SIZE];
    unsigned char id[KEYGATE_ID_MAX];
};

struct keygate_store {
    int directory;
    int lock;
};

enum keygate_record {
    KEYGATE_RECORD_ERROR,
    KEYGATE_RECORD_EMPTY,
    KEYGATE_RECORD_READY
};

int keygate_store_open(struct keygate_store *, const char *);
void keygate_store_close(struct keygate_store *);
enum keygate_record keygate_store_read(const struct keygate_store *, struct keygate_credential *);
int keygate_store_save(const struct keygate_store *, const struct keygate_credential *);

#endif
