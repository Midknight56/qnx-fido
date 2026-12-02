#include <fido.h>
#include <stdio.h>

int
main(void)
{
    fido_dev_t *dev;

    fido_init(0);
    dev = fido_dev_new();
    if (dev == NULL) {
        fputs("fido_dev_new returned NULL\n", stderr);
        return 1;
    }

    fido_dev_free(&dev);
    puts("OK");
    return 0;
}
