# User-space tools only: no kernel tree, chroot, or kupfer invocation.
CC = cc
CROSS_CC = aarch64-linux-gnu-gcc
CFLAGS = -O2 -std=c11 -Wall -Wextra -Werror -Wconversion
BUILD_DIR ?= /tmp/elish-fingerprint-tools

.PHONY: all aarch64 check clean
all: $(BUILD_DIR)/fpc-qsee-probe

$(BUILD_DIR):
	mkdir -p $@

$(BUILD_DIR)/fpc-qsee-probe: fpc-qsee-probe.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) $< -o $@

aarch64: fpc-qsee-probe.c | $(BUILD_DIR)
	$(CROSS_CC) $(CFLAGS) -static $< -o $(BUILD_DIR)/fpc-qsee-probe-aarch64

$(BUILD_DIR)/test-fpc-qsee-probe: test-fpc-qsee-probe.c fpc-qsee-probe.c | $(BUILD_DIR)
	$(CC) $(CFLAGS) $< -o $@

check: $(BUILD_DIR)/test-fpc-qsee-probe
	@set -e; for scenario in success ta-positive ta-negative tee-error ioctl-error empty-hwid missing-ta wrong-tee; do \
		$(BUILD_DIR)/test-fpc-qsee-probe $$scenario; \
	done

clean:
	rm -f $(BUILD_DIR)/fpc-qsee-probe $(BUILD_DIR)/fpc-qsee-probe-aarch64 $(BUILD_DIR)/test-fpc-qsee-probe
