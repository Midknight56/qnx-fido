/* Copyright 2026 Adrian Ferguson
 * SPDX-License-Identifier: Apache-2.0
 */
#ifndef KEYGATE_AUDIT_H
#define KEYGATE_AUDIT_H

int audit_open(void);
int audit_record(int fd, const char *key, const char *action, const char *result);

#endif
