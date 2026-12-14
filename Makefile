# QNX SDP 8.0 Makefile for Real-Time Sensor Telemetry & IPC Watchdog
#
# Usage:
#   source ~/qnx800/qnxsdp-env.sh
#   make ARCH=x86_64      # Build for QEMU x86_64 target (default)
#   make ARCH=aarch64le   # Build for Raspberry Pi 4 / 5 (ARM64) target
#   make clean            # Remove build artifacts

ARCH ?= x86_64

ifeq ($(ARCH),x86_64)
	QCC_TARGET = -Vgcc_ntox86_64
else ifeq ($(ARCH),aarch64le)
	QCC_TARGET = -Vgcc_ntoaarch64le
else
	$(error Unsupported ARCH '$(ARCH)'. Use x86_64 or aarch64le)
endif

CC      = qcc
CFLAGS  = $(QCC_TARGET) -Wall -Wextra -O2 -Isrc
LDFLAGS = $(QCC_TARGET)

BIN_DIR = bin/$(ARCH)
TARGETS = $(BIN_DIR)/telemetry_watchdog \
          $(BIN_DIR)/telemetry_resmgr \
          $(BIN_DIR)/telemetry_client

.PHONY: all clean

all: $(TARGETS)

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(BIN_DIR)/telemetry_watchdog: src/telemetry_watchdog.c src/telemetry_common.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ src/telemetry_watchdog.c $(LDFLAGS)

$(BIN_DIR)/telemetry_resmgr: src/telemetry_resmgr.c src/telemetry_common.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ src/telemetry_resmgr.c $(LDFLAGS)

$(BIN_DIR)/telemetry_client: src/telemetry_client.c src/telemetry_common.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ src/telemetry_client.c $(LDFLAGS)

clean:
	rm -rf bin
