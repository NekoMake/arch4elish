/* SPDX-License-Identifier: MIT */
/* Read-only sensor OTP query through the QSEECOM TEE ABI in patch 0011.
 * Requires an already powered/reset FPC sensor and an already loaded fpcenu.
 * Does not initialize, enroll, delete, or access fingerprint templates.
 */
#define _GNU_SOURCE
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <linux/tee.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

enum { QSEECOM_IMPL_ID = 5, BULK_SIZE = 4096, MSG_SIZE = 64 };
struct shared { void *data; size_t size; int id; };

static int allocate(int fd, size_t size, struct shared *shm)
{
    struct tee_ioctl_shm_alloc_data arg = { .size = size };
    int memfd = ioctl(fd, TEE_IOC_SHM_ALLOC, &arg);
    if (memfd < 0) return -1;
    void *p = mmap(NULL, arg.size, PROT_READ | PROT_WRITE, MAP_SHARED, memfd, 0);
    int saved = errno;
    close(memfd);
    if (p == MAP_FAILED) { errno = saved; return -1; }
    *shm = (struct shared){ .data = p, .size = arg.size, .id = arg.id };
    memset(p, 0, arg.size);
    return 0;
}

static void put32(void *base, size_t offset, uint32_t value)
{
    value = htole32(value);
    memcpy((char *)base + offset, &value, sizeof(value));
}

static uint32_t get32(const void *base, size_t offset)
{
    uint32_t value;
    memcpy(&value, (const char *)base + offset, sizeof(value));
    return le32toh(value);
}

int main(int argc, char **argv)
{
    const char *device = argc == 2 ? argv[1] : "/dev/tee0";
    if (argc > 2 || (argc == 2 && (!strcmp(argv[1], "--help") || argv[1][0] != '/'))) {
        fprintf(stderr, "Usage: %s [/dev/teeN]\nRequires FPC power/reset and loaded fpcenu; sends one OTP query.\n", argv[0]);
        return argc == 2 && !strcmp(argv[1], "--help") ? 0 : 2;
    }
    int fd = open(device, O_RDWR | O_CLOEXEC);
    if (fd < 0) { perror(device); return 1; }
    struct shared name = {0}, message = {0}, bulk = {0};
    int rc = 1, session_open = 0;
    const char *stage = "TEE version";
    struct tee_ioctl_version_data version = {0};
    struct {
        struct tee_ioctl_open_session_arg arg;
        struct tee_ioctl_param param[1];
    } open_req = {0};
    struct {
        struct tee_ioctl_invoke_arg arg;
        struct tee_ioctl_param param[4];
    } invoke_req = {0};
    if (ioctl(fd, TEE_IOC_VERSION, &version) < 0) goto fail;
    if (version.impl_id != QSEECOM_IMPL_ID) {
        fprintf(stderr, "%s: expected QSEECOM implementation 5, got %u\n", device, version.impl_id);
        goto out;
    }
    stage = "allocate shared memory";
    if (allocate(fd, 64, &name) || allocate(fd, 4096, &message) ||
        allocate(fd, BULK_SIZE, &bulk)) goto fail;
    memcpy(name.data, "fpcenu", sizeof("fpcenu"));
    open_req.arg.num_params = 1;
    open_req.param[0] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_INPUT,
        .b = sizeof("fpcenu"), .c = (uint32_t)name.id,
    };
    struct tee_ioctl_buf_data buf = {
        .buf_ptr = (uintptr_t)&open_req, .buf_len = sizeof(open_req),
    };
    stage = "open fpcenu (must already be loaded)";
    if (ioctl(fd, TEE_IOC_OPEN_SESSION, &buf) < 0) goto fail;
    if (open_req.arg.ret) {
        fprintf(stderr, "open fpcenu: TEE status=0x%08x origin=%u\n",
                open_req.arg.ret, open_req.arg.ret_origin);
        goto out;
    }
    session_open = 1;
    put32(message.data, 0, BULK_SIZE);
    /* Header offset 4 is patched to a 32-bit physical address by the kernel. */
    put32(bulk.data, 0, 10);
    put32(bulk.data, 4, 6);
    invoke_req.arg.session = open_req.arg.session;
    invoke_req.arg.num_params = 4;
    invoke_req.param[0] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_INPUT,
        .b = MSG_SIZE, .c = (uint32_t)message.id,
    };
    invoke_req.param[1] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_OUTPUT,
        .a = MSG_SIZE, .b = MSG_SIZE, .c = (uint32_t)message.id,
    };
    invoke_req.param[2] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_VALUE_INPUT, .a = 4, .b = 4,
    };
    invoke_req.param[3] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_INOUT,
        .b = BULK_SIZE, .c = (uint32_t)bulk.id,
    };
    buf = (struct tee_ioctl_buf_data){
        .buf_ptr = (uintptr_t)&invoke_req, .buf_len = sizeof(invoke_req),
    };
    stage = "OTP query (module 10, command 6)";
    if (ioctl(fd, TEE_IOC_INVOKE, &buf) < 0) goto fail;
    if (invoke_req.arg.ret) {
        fprintf(stderr, "invoke: TEE status=0x%08x origin=%u\n",
                invoke_req.arg.ret, invoke_req.arg.ret_origin);
        goto out;
    }
    int32_t status = (int32_t)get32(message.data, MSG_SIZE);
    if (status) {
        fprintf(stderr, "fpcenu OTP query: TA status=%" PRId32 "\n", status);
        goto out;
    }
    uint16_t hwid;
    memcpy(&hwid, (char *)bulk.data + 8, sizeof(hwid));
    hwid = le16toh(hwid);
    if (!hwid || hwid == UINT16_MAX) {
        fprintf(stderr, "fpcenu returned an invalid HWID: 0x%04x\n", hwid);
        goto out;
    }
    printf("{\"module\":10,\"command\":6,\"ta_status\":0,"
           "\"hardware_id\":\"0x%04x\",\"device_id\":\"0x%04x\","
           "\"factory\":\"0x%02x\",\"revision\":%u}\n",
           hwid, hwid & 0xff00, hwid & 0xf0, hwid & 0x0f);
    rc = 0;
    goto out;
fail:
    fprintf(stderr, "%s: %s\n", stage, strerror(errno));
out:
    if (session_open) {
        struct tee_ioctl_close_session_arg arg = { .session = open_req.arg.session };
        if (ioctl(fd, TEE_IOC_CLOSE_SESSION, &arg) < 0) {
            perror("close session");
            rc = 1;
        }
    }
    if (bulk.data) munmap(bulk.data, bulk.size);
    if (message.data) munmap(message.data, message.size);
    if (name.data) munmap(name.data, name.size);
    close(fd);
    return rc;
}
