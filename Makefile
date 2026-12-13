# ParkGate RT - build
#
# QNX 8.0 target (default):
#   source ~/qnx800/qnxsdp-env.sh
#   make QNX_VARIANT=gcc_ntox86_64
#
# Host build for the CI harness:
#   make PLATFORM=host
#
# SPDX-License-Identifier: Apache-2.0

PLATFORM ?= qnx
QNX_VARIANT ?= gcc_ntox86_64

CFLAGS  = -std=gnu11 -O2 -g -Wall -Wextra -Wno-unused-parameter
CFLAGS += -Iinclude -Isrc/platform
LDFLAGS =
LDLIBS  =

ifeq ($(PLATFORM),qnx)
CC        = qcc
QCCFLAGS  = -V$(QNX_VARIANT)
CFLAGS   += -D_QNX_SOURCE
LDLIBS   += -lsocket
PLATFORM_SRC = src/platform/pg_platform_qnx.c
CLIENT_SRC   = src/client/pg_client_qnx.c
else
CC        ?= cc
QCCFLAGS  =
PLATFORM_SRC = src/platform/pg_platform_host.c
CLIENT_SRC   = src/client/pg_client_host.c
LDLIBS   += -pthread
endif

CORE_SRC = src/core/pg_ring.c src/core/pg_lat.c src/core/pg_bay.c \
           src/core/pg_gate.c src/core/pg_app.c src/core/pg_devctl.c \
           src/core/pg_scenario.c

APP_SRC = src/parklock.c $(CORE_SRC) $(PLATFORM_SRC)
TOOL_SRC = src/tools/parkctl.c src/core/pg_scenario.c src/core/pg_gate.c $(CLIENT_SRC)

all: parklock parkctl

parklock: $(APP_SRC) $(wildcard include/parkgate/*.h)
	$(CC) $(QCCFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(APP_SRC) $(LDLIBS)

parkctl: $(TOOL_SRC) $(wildcard include/parkgate/*.h)
	$(CC) $(QCCFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ $(TOOL_SRC) $(LDLIBS)

test_core: tests/test_core.c $(CORE_SRC) $(wildcard include/parkgate/*.h)
	$(CC) $(QCCFLAGS) $(CFLAGS) $(LDFLAGS) -o $@ tests/test_core.c $(CORE_SRC) $(LDLIBS)

check: test_core
	./test_core

clean:
	rm -f parklock parkctl test_core

.PHONY: all clean check
