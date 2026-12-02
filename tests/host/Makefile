# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
CC = gcc
CPPFLAGS += -I../../include -I../../src/fido-hid/core
CFLAGS += -std=c11 -Wall -Wextra -Werror
runner = ../../build/host/test_contracts

.PHONY: test
test: $(runner)
	$(runner)

$(runner): test_contracts.c $(wildcard ../../include/*.h ../../src/fido-hid/core/*.h)
	mkdir -p $(@D)
	$(CC) $(CPPFLAGS) $(CFLAGS) $< -o $@
