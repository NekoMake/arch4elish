# User-space tools only: no kernel tree, chroot, or kupfer invocation.
CC = cc
CROSS_CC = aarch64-linux-gnu-gcc
CFLAGS = -O2 -std=c11 -Wall -Wextra -Werror -Wconversion \
	-I. -Ithird_party/QCBOR/inc -Ithird_party/QCBOR/inc/qcbor
BUILD_DIR ?= /tmp/elish-fingerprint-tools

FPC_LIB_SRCS = gatekeeper_client.c gatekeeper_protocol.c \
	third_party/QCBOR/src/ieee754.c \
	third_party/QCBOR/src/qcbor_decode.c \
	third_party/QCBOR/src/qcbor_encode.c \
	third_party/QCBOR/src/qcbor_err_to_str.c \
	third_party/QCBOR/src/UsefulBuf.c
FPC_CLIENT_SRCS = fpc-qsee-client.c $(FPC_LIB_SRCS)
FPC_HEADERS = fpc-qsee-client.h gatekeeper_client.h gatekeeper_protocol.h
FPC_LDLIBS = -lm

.PHONY: all aarch64 check clean
all: $(BUILD_DIR)/fpc-qsee-probe $(BUILD_DIR)/fpc-db-export

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/fpc-qsee-probe: fpc-qsee-probe.c $(FPC_CLIENT_SRCS) $(FPC_HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) fpc-qsee-probe.c $(FPC_CLIENT_SRCS) -o $@ $(FPC_LDLIBS)

$(BUILD_DIR)/fpc-db-export: fpc-db-export.c $(FPC_CLIENT_SRCS) $(FPC_HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) fpc-db-export.c $(FPC_CLIENT_SRCS) -o $@ $(FPC_LDLIBS)

aarch64: fpc-qsee-probe.c fpc-db-export.c $(FPC_CLIENT_SRCS) $(FPC_HEADERS) | $(BUILD_DIR)
	$(CROSS_CC) $(CFLAGS) -static fpc-qsee-probe.c $(FPC_CLIENT_SRCS) -o $(BUILD_DIR)/fpc-qsee-probe-aarch64 $(FPC_LDLIBS)
	$(CROSS_CC) $(CFLAGS) -static fpc-db-export.c $(FPC_CLIENT_SRCS) -o $(BUILD_DIR)/fpc-db-export-aarch64 $(FPC_LDLIBS)

$(BUILD_DIR)/test-fpc-qsee-probe: test-fpc-qsee-probe.c fpc-qsee-probe.c $(FPC_CLIENT_SRCS) $(FPC_HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) test-fpc-qsee-probe.c $(FPC_LIB_SRCS) -o $@ $(FPC_LDLIBS)

$(BUILD_DIR)/test-fpc-qsee-client: test-fpc-qsee-client.c fpc-qsee-client.c $(FPC_LIB_SRCS) $(FPC_HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -pthread test-fpc-qsee-client.c $(FPC_LIB_SRCS) -o $@ $(FPC_LDLIBS)

$(BUILD_DIR)/test-fpc-db-export: test-fpc-db-export.c fpc-db-export.c $(FPC_HEADERS) | $(BUILD_DIR)
	$(CC) $(CFLAGS) test-fpc-db-export.c -o $@

check: $(BUILD_DIR)/test-fpc-qsee-probe $(BUILD_DIR)/test-fpc-qsee-client $(BUILD_DIR)/test-fpc-db-export
	@set -e; for scenario in success ta-positive ta-negative init-error tee-error ioctl-error empty-hwid missing-ta wrong-tee; do \
		$(BUILD_DIR)/test-fpc-qsee-probe $$scenario; \
	done
	@set -e; for scenario in auth-success auth-status auth-errors wrong-tee missing-ta capture db-flow db-write bio-ops irq-wait keymaster gatekeeper db-blob hw-auth capture-sequence; do \
		$(BUILD_DIR)/test-fpc-qsee-client $$scenario; \
	done
	@set -e; for scenario in success unstable readonly mismatch init-error existing-backup bad-format preflight-changed; do \
		$(BUILD_DIR)/test-fpc-db-export $$scenario; \
	done

clean:
	rm -f $(BUILD_DIR)/fpc-qsee-probe $(BUILD_DIR)/fpc-qsee-probe-aarch64 \
		$(BUILD_DIR)/fpc-db-export $(BUILD_DIR)/fpc-db-export-aarch64 \
		$(BUILD_DIR)/test-fpc-qsee-probe $(BUILD_DIR)/test-fpc-qsee-client $(BUILD_DIR)/test-fpc-db-export
