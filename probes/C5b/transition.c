#include <errno.h>
#include <secpol/secpol.h>
#include <stdio.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    if (argc != 2 || geteuid() != 0) {
        fputs("usage as root: c5b-transition policy-file\n", stderr);
        return 2;
    }

    secpol_file_t *policy = secpol_open(argv[1], 0);
    if (policy == NULL) {
        perror("secpol_open");
        return 2;
    }

    uint32_t locked = secpol_get_type_id(policy, "svc_locked");
    uint32_t unlocked = secpol_get_type_id(policy, "svc_unlocked");
    if (locked == SECPOL_INVALID_TYPE || unlocked == SECPOL_INVALID_TYPE ||
        locked == unlocked || secpol_type_id() != locked) {
        fputs("expected svc_locked at launch and a distinct svc_unlocked target\n", stderr);
        secpol_close(policy);
        return 2;
    }

    int status = secpol_transition_type(policy, "svc_unlocked", SECPOL_TYPE_NAME);
    int error = errno;
    uint32_t current = secpol_type_id();
    secpol_close(policy);

    if (status == 0 && current == unlocked) {
        puts("svc_locked to svc_unlocked: secpol_transition_type accepted, now svc_unlocked");
        return 0;
    }
    if (status == -1 && error == EPERM && current == locked) {
        puts("svc_locked to svc_unlocked: secpol_transition_type refused (EPERM), still svc_locked");
        return 1;
    }
    fprintf(stderr, "unexpected transition: return %d, errno %d, type %u\n",
            status, error, (unsigned)current);
    return 2;
}
