# LegacyGuard build
#
#   make                 build for QNX 8.0 x86_64 (QEMU target) with qcc   <- the real build
#   make QNX_ARCH=aarch64le   build for QNX 8.0 on 64-bit ARM (e.g. Raspberry Pi)
#   make host-test       build + run unit tests on a Linux/POSIX host (test-only shim)
#
# Source the QNX SDP environment first (qnxsdp-env.sh) so that qcc is on PATH.

QNX_ARCH ?= x86_64
CFLAGS_COMMON = -std=gnu11 -O2 -Wall -Wextra -Wno-unused-parameter
SRC_COMMON = common/lg_common.c common/modbus.c common/lg_link.c common/lg_ipc.c

BIN := build/qnx-$(QNX_ARCH)
HOST := build/host

.PHONY: all qnx host host-test clean

all: qnx

qnx: CC = qcc -Vgcc_nto$(QNX_ARCH)
qnx: LDLIBS = -lsocket
qnx: $(BIN)/lg_guard $(BIN)/lg_agent $(BIN)/lg_legacy $(BIN)/lg_plugin_alarm $(BIN)/lg_plugin_csv $(BIN)/lg_panel

$(BIN)/lg_guard: guard/lg_guard.c guard/envelope.c $(SRC_COMMON) | $(BIN)
	$(CC) $(CFLAGS_COMMON) -o $@ $^ $(LDLIBS)
$(BIN)/lg_agent: agent/lg_agent.c guard/envelope.c $(SRC_COMMON) | $(BIN)
	$(CC) $(CFLAGS_COMMON) -o $@ $^ $(LDLIBS)
$(BIN)/lg_legacy: legacy/lg_legacy.c $(SRC_COMMON) | $(BIN)
	$(CC) $(CFLAGS_COMMON) -o $@ $^ $(LDLIBS)
$(BIN)/lg_plugin_alarm: plugins/lg_plugin_alarm.c $(SRC_COMMON) | $(BIN)
	$(CC) $(CFLAGS_COMMON) -o $@ $^ $(LDLIBS)
$(BIN)/lg_plugin_csv: plugins/lg_plugin_csv.c $(SRC_COMMON) | $(BIN)
	$(CC) $(CFLAGS_COMMON) -o $@ $^ $(LDLIBS)
$(BIN)/lg_panel: panel/lg_panel.c $(SRC_COMMON) | $(BIN)
	$(CC) $(CFLAGS_COMMON) -o $@ $^ $(LDLIBS)

# ---- host (Linux) test build: NOT the submission, only for testing logic ----
host: $(HOST)/lg_guard $(HOST)/lg_agent $(HOST)/lg_legacy $(HOST)/lg_plugin_alarm $(HOST)/lg_plugin_csv $(HOST)/lg_panel $(HOST)/test_envelope $(HOST)/test_modbus

$(HOST)/lg_guard: guard/lg_guard.c guard/envelope.c $(SRC_COMMON) | $(HOST)
	cc $(CFLAGS_COMMON) -o $@ $^ -lpthread
$(HOST)/lg_agent: agent/lg_agent.c guard/envelope.c $(SRC_COMMON) | $(HOST)
	cc $(CFLAGS_COMMON) -o $@ $^ -lpthread
$(HOST)/lg_legacy: legacy/lg_legacy.c $(SRC_COMMON) | $(HOST)
	cc $(CFLAGS_COMMON) -o $@ $^ -lpthread
$(HOST)/lg_plugin_alarm: plugins/lg_plugin_alarm.c $(SRC_COMMON) | $(HOST)
	cc $(CFLAGS_COMMON) -o $@ $^ -lpthread
$(HOST)/lg_plugin_csv: plugins/lg_plugin_csv.c $(SRC_COMMON) | $(HOST)
	cc $(CFLAGS_COMMON) -o $@ $^ -lpthread
$(HOST)/lg_panel: panel/lg_panel.c $(SRC_COMMON) | $(HOST)
	cc $(CFLAGS_COMMON) -o $@ $^ -lpthread
$(HOST)/test_envelope: tests/test_envelope.c guard/envelope.c common/lg_common.c | $(HOST)
	cc $(CFLAGS_COMMON) -o $@ $^ -lpthread
$(HOST)/test_modbus: tests/test_modbus.c common/modbus.c common/lg_link.c common/lg_common.c | $(HOST)
	cc $(CFLAGS_COMMON) -o $@ $^ -lpthread

host-test: host
	$(HOST)/test_envelope
	$(HOST)/test_modbus

$(BIN) $(HOST):
	mkdir -p $@

clean:
	rm -rf build
