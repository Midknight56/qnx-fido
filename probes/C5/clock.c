#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/procmgr.h>
#include <time.h>
#include <unistd.h>

int main(int argc, char **argv)
{
    struct timespec now;

    if (argc != 2 || (strcmp(argv[1], "keep") && strcmp(argv[1], "drop")) || geteuid() != 0) {
        fputs("usage as root: clock-probe keep|drop\n", stderr);
        return 2;
    }
    if (strcmp(argv[1], "drop") == 0) {
        int error = procmgr_ability(0, PROCMGR_ADN_ROOT | PROCMGR_AOP_DENY |
                                   PROCMGR_AOP_LOCK | PROCMGR_AID_CLOCKSET,
                                   PROCMGR_AID_EOL);
        if (error != 0) {
            fprintf(stderr, "procmgr_ability: %s\n", strerror(error));
            return 2;
        }
    }
    if (clock_gettime(CLOCK_REALTIME, &now) == -1) {
        perror("clock_gettime");
        return 2;
    }
    if (clock_settime(CLOCK_REALTIME, &now) == 0) {
        printf("%s: clock_settime accepted\n", argv[1]);
        return 0;
    }
    if (errno == EPERM) {
        printf("%s: clock_settime refused (EPERM)\n", argv[1]);
        return 1;
    }
    perror("clock_settime");
    return 2;
}
