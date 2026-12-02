/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], "verify") != 0)
        return 2;
    FILE *input = fopen("/tmp/keygate-t6/verifier-case", "r");
    char mode[32];
    if (!input || !fgets(mode, sizeof mode, input))
        return 2;
    fclose(input);
    if (strcmp(mode, "empty\n") == 0)
        return 0;

    fputs("VERIFIED ", stdout);
    int size = strcmp(mode, "truncated\n") == 0 ? 63 : 64;
    int digit = strcmp(mode, "uppercase\n") == 0 ? 'A' : 'a';
    int has_nul = strcmp(mode, "nul\n") == 0;
    for (int i = 0; i < size; i++)
        putchar(has_nul && i == 7 ? '\0' : digit);
    if (strcmp(mode, "unterminated\n") == 0)
        return 0;
    putchar('\n');
    if (strcmp(mode, "extra\n") == 0)
        puts("VERIFIED extra");
    return strcmp(mode, "failed\n") == 0 ? 1 : 0;
}
