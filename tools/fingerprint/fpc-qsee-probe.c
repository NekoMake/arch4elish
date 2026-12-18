/* SPDX-License-Identifier: MIT */
/* Sensor OTP query through the QSEECOM TEE ABI in patch 0011.
 * Requires an already powered/reset FPC sensor and an already loaded fpcenu.
 * Opens the TA sensor context (module 10, command 0) before the read-only OTP
 * query (module 10, command 6).  It does not enroll, delete, or access
 * fingerprint templates.
 */
#define _GNU_SOURCE
#include "fpc-qsee-client.h"

#include <endian.h>
#include <errno.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

int main(int argc, char **argv)
{
    const char *device = argc == 2 ? argv[1] : "/dev/tee0";
    if (argc > 2 || (argc == 2 && (!strcmp(argv[1], "--help") || argv[1][0] != '/'))) {
        fprintf(stderr, "Usage: %s [/dev/teeN]\nRequires FPC power/reset and loaded fpcenu; sends one OTP query.\n", argv[0]);
        return argc == 2 && !strcmp(argv[1], "--help") ? 0 : 2;
    }

    struct fpc_qsee *ctx = NULL;
    int ret = fpc_qsee_open(device, "fpcenu", &ctx);
    if (ret) {
        fprintf(stderr, "%s: %s\n", device, strerror(-ret));
        return 1;
    }

    int rc = 1;
    int32_t status = 0;

    const char *stage = "sensor init (module 10, command 0)";
    ret = fpc_qsee_sensor_init(ctx, &status);
    if (ret) {
        fprintf(stderr, "%s: %s\n", stage, strerror(-ret));
        goto out;
    }
    if (status) {
        fprintf(stderr, "fpcenu init: TA status=%" PRId32 "\n", status);
        goto out;
    }

    stage = "OTP query (module 10, command 6)";
    uint16_t hwid = 0;
    ret = fpc_qsee_sensor_otp_info(ctx, &hwid, &status);
    if (ret) {
        fprintf(stderr, "%s: %s\n", stage, strerror(-ret));
        goto out;
    }
    if (status) {
        fprintf(stderr, "fpcenu OTP query: TA status=%" PRId32 "\n", status);
        goto out;
    }
    if (!hwid || hwid == UINT16_MAX) {
        fprintf(stderr, "fpcenu returned an invalid HWID: 0x%04x\n", hwid);
        goto out;
    }
    printf("{\"module\":10,\"command\":6,\"ta_status\":0,"
           "\"hardware_id\":\"0x%04x\",\"device_id\":\"0x%04x\","
           "\"factory\":\"0x%02x\",\"revision\":%u}\n",
           hwid, hwid & 0xff00, hwid & 0xf0, hwid & 0x0f);
    rc = 0;

out:
    ret = fpc_qsee_close(ctx);
    if (ret) {
        perror("close session");
        rc = 1;
    }
    return rc;
}
