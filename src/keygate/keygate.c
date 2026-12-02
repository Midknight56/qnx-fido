/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include "credential.h"
#include "fido_dev.h"

#include <fido.h>
#include <fido/es256.h>
#include <openssl/rand.h>
#include <openssl/sha.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define DEFAULT_STORE "/etc/keygate"
#define USER_PRESENT 0x01u

static const char rp_id[] = "keygate.local";

static const char *enroll(fido_dev_t *device, const unsigned char challenge[32],
    struct keygate_credential *record)
{
    static const unsigned char user_id[] = "technician";
    fido_cred_t *credential = fido_cred_new();
    const char *error = "could not prepare enrollment";
    if (!credential ||
        fido_cred_set_type(credential, COSE_ES256) != FIDO_OK ||
        fido_cred_set_clientdata_hash(credential, challenge, 32) != FIDO_OK ||
        fido_cred_set_rp(credential, rp_id, "Keygate") != FIDO_OK ||
        fido_cred_set_user(credential, user_id, sizeof user_id - 1,
            "technician", "Technician", NULL) != FIDO_OK ||
        fido_cred_set_rk(credential, FIDO_OPT_FALSE) != FIDO_OK)
        goto done;

    error = "key did not enroll";
    if (fido_dev_make_cred(device, credential, NULL) != FIDO_OK)
        goto done;
    error = "touch";
    if (!(fido_cred_flags(credential) & USER_PRESENT))
        goto done;
    error = "credential proof";
    int rc = fido_cred_x5c_len(credential) ? fido_cred_verify(credential) :
        fido_cred_verify_self(credential);
    if (rc != FIDO_OK)
        goto done;

    size_t id_size = fido_cred_id_len(credential);
    if (id_size == 0 || id_size > sizeof record->id ||
        fido_cred_pubkey_len(credential) != sizeof record->public_key)
        goto done;
    record->id_size = id_size;
    record->counter = fido_cred_sigcount(credential);
    memcpy(record->id, fido_cred_id_ptr(credential), id_size);
    memcpy(record->public_key, fido_cred_pubkey_ptr(credential), sizeof record->public_key);
    error = NULL;

done:
    fido_cred_free(&credential);
    return error;
}

static const char *verify(fido_dev_t *device, const unsigned char challenge[32],
    struct keygate_credential *record)
{
    fido_assert_t *answer = fido_assert_new();
    es256_pk_t *key = es256_pk_new();
    const char *error = "could not prepare verification";
    if (!answer || !key ||
        es256_pk_from_ptr(key, record->public_key, sizeof record->public_key) != FIDO_OK ||
        fido_assert_set_rp(answer, rp_id) != FIDO_OK ||
        fido_assert_set_clientdata_hash(answer, challenge, 32) != FIDO_OK ||
        fido_assert_allow_cred(answer, record->id, record->id_size) != FIDO_OK ||
        fido_assert_set_up(answer, FIDO_OPT_TRUE) != FIDO_OK)
        goto done;

    error = "key did not answer";
    if (fido_dev_get_assert(device, answer, NULL) != FIDO_OK)
        goto done;
    error = "credential ID";
    if (fido_assert_count(answer) != 1)
        goto done;
    size_t id_size = fido_assert_id_len(answer, 0);
    if (id_size != 0 && (id_size != record->id_size ||
        memcmp(fido_assert_id_ptr(answer, 0), record->id, id_size) != 0))
        goto done;
    error = "touch";
    if (!(fido_assert_flags(answer, 0) & USER_PRESENT))
        goto done;
    error = "signature";
    if (fido_assert_verify(answer, 0, COSE_ES256, key) != FIDO_OK)
        goto done;
    error = "counter";
    uint32_t counter = fido_assert_sigcount(answer, 0);
    if (counter <= record->counter)
        goto done;

    record->counter = counter;
    error = NULL;

done:
    es256_pk_free(&key);
    fido_assert_free(&answer);
    return error;
}

static const char *run_key(int enrolling, struct keygate_credential *record)
{
    unsigned char challenge[32];
    if (RAND_bytes(challenge, sizeof challenge) != 1)
        return "could not create fresh challenge";

    fido_init(FIDO_DISABLE_U2F_FALLBACK);
    fido_dev_t *device = fido_dev_new();
    const char *error = "could not open security key";
    if (device && fido_dev_set_timeout(device, 30000) == FIDO_OK &&
        fido_dev_open(device, FIDO_DEVICE_PATH) == FIDO_OK) {
        if (fido_dev_is_fido2(device))
            error = enrolling ? enroll(device, challenge, record) : verify(device, challenge, record);
        fido_dev_close(device);
    }
    fido_dev_free(&device);
    return error;
}

static int print_verified(const unsigned char digest[SHA256_DIGEST_LENGTH])
{
    static const char hex[] = "0123456789abcdef";
    char identity[SHA256_DIGEST_LENGTH * 2 + 1];
    for (size_t i = 0; i < SHA256_DIGEST_LENGTH; ++i) {
        identity[i * 2] = hex[digest[i] >> 4];
        identity[i * 2 + 1] = hex[digest[i] & 15];
    }
    identity[sizeof identity - 1] = '\0';
    return printf("VERIFIED %s\n", identity) >= 0 && fflush(stdout) == 0;
}

int main(int argc, char **argv)
{
    if (argc < 2 || argc > 3 || (strcmp(argv[1], "enroll") && strcmp(argv[1], "verify"))) {
        fputs("Usage: keygate enroll|verify [STORE_DIRECTORY]\n", stderr);
        return 2;
    }
    if (geteuid() != 0) {
        fputs("Refused: root is required\n", stderr);
        return 1;
    }
    umask(077);
    int enrolling = strcmp(argv[1], "enroll") == 0;
    struct keygate_store store = {.directory = -1, .lock = -1};
    struct keygate_credential record = {0};
    unsigned char identity[SHA256_DIGEST_LENGTH];
    const char *error = "could not open private store";
    if (keygate_store_open(&store, argc == 3 ? argv[2] : DEFAULT_STORE) == -1)
        goto done;

    enum keygate_record state = keygate_store_read(&store, &record);
    error = "could not read credential";
    if (state == KEYGATE_RECORD_ERROR)
        goto done;
    if (enrolling && state == KEYGATE_RECORD_READY) {
        error = "a credential is already enrolled";
        goto done;
    }
    if (!enrolling && state == KEYGATE_RECORD_EMPTY) {
        error = "no enrolled credential";
        goto done;
    }
    error = run_key(enrolling, &record);
    if (error)
        goto done;
    error = "could not identify credential";
    if (!enrolling && !SHA256(record.id, record.id_size, identity))
        goto done;
    error = "could not save credential";
    if (keygate_store_save(&store, &record) == -1)
        goto done;
    error = NULL;

done:
    keygate_store_close(&store);
    if (error) {
        fprintf(stderr, "Refused: %s\n", error);
        return 1;
    }
    if (!enrolling && !print_verified(identity))
        return 3;
    return 0;
}
