/* SPDX-License-Identifier: MIT */
/* Exercise failure handling without a sensor or any secure-world calls. */
#define _GNU_SOURCE
#include <assert.h>
#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/tee.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

static unsigned char memory[3][4096];
static unsigned allocations, invocations, closes;
static const char *scenario;
static int mock_open(const char *path, int flags, ...)
{
    (void)path; (void)flags;
    return 10;
}
static int mock_close(int fd) { (void)fd; return 0; }
static void *mock_mmap(void *a, size_t n, int p, int f, int fd, off_t o)
{
    (void)a; (void)n; (void)p; (void)f; (void)o;
    assert(fd >= 100 && fd < 103);
    return memory[fd - 100];
}
static int mock_munmap(void *p, size_t n) { (void)p; (void)n; return 0; }
static int mock_ioctl(int fd, unsigned long op, ...)
{
    (void)fd;
    va_list args;
    va_start(args, op);
    void *p = va_arg(args, void *);
    va_end(args);
    if (op == TEE_IOC_VERSION) {
        ((struct tee_ioctl_version_data *)p)->impl_id =
            !strcmp(scenario, "wrong-tee") ? 1 : 5;
    } else if (op == TEE_IOC_SHM_ALLOC) {
        struct tee_ioctl_shm_alloc_data *a = p;
        assert(allocations < 3 && a->size <= 4096);
        a->id = (int32_t)allocations;
        return 100 + (int)allocations++;
    } else if (op == TEE_IOC_OPEN_SESSION) {
        struct tee_ioctl_buf_data *b = p;
        struct tee_ioctl_open_session_arg *a = (void *)(uintptr_t)b->buf_ptr;
        assert(!strcmp((char *)memory[0], "fpcenu"));
        if (!strcmp(scenario, "missing-ta")) { errno = ENOENT; return -1; }
        a->session = 0; /* Session zero is valid and must also be closed. */
    } else if (op == TEE_IOC_INVOKE) {
        struct tee_ioctl_buf_data *b = p;
        struct tee_ioctl_invoke_arg *a = (void *)(uintptr_t)b->buf_ptr;
        invocations++;
        assert(*(uint32_t *)memory[2] == htole32(10));
        uint32_t command = le32toh(*(uint32_t *)(memory[2] + 4));
        if (!strcmp(scenario, "ioctl-error")) { errno = EOVERFLOW; return -1; }
        if (!strcmp(scenario, "tee-error")) { a->ret = 1; return 0; }
        uint32_t status = 0;
        if (command == 0) {
            status = !strcmp(scenario, "init-error") ? 1062u : 0u;
        } else {
            assert(command == 6);
            status = !strcmp(scenario, "ta-positive") ? 1062u :
                     !strcmp(scenario, "ta-negative") ? UINT32_MAX : 0u;
        }
        status = htole32(status);
        memcpy(memory[1] + 64, &status, 4);
        if (command == 6) {
            uint16_t hwid = htole16(!strcmp(scenario, "empty-hwid") ? 0 : 0x1811);
            memcpy(memory[2] + 8, &hwid, 2);
        }
    } else if (op == TEE_IOC_CLOSE_SESSION) {
        closes++;
    } else {
        abort();
    }
    return 0;
}

#define main probe_main
#define open mock_open
#define close mock_close
#define mmap mock_mmap
#define munmap mock_munmap
#define ioctl mock_ioctl
#include "fpc-qsee-client.c"
#include "fpc-qsee-probe.c"
#undef main

int main(int argc, char **argv)
{
    assert(argc == 2);
    scenario = argv[1];
    char *probe_argv[] = {"fpc-qsee-probe", NULL};
    int result = probe_main(1, probe_argv);
    int pre_session = !strcmp(scenario, "wrong-tee") || !strcmp(scenario, "missing-ta");
    unsigned expected_invocations = pre_session ? 0u :
        (!strcmp(scenario, "init-error") || !strcmp(scenario, "tee-error") ||
         !strcmp(scenario, "ioctl-error")) ? 1u : 2u;
    assert(invocations == expected_invocations);
    assert(closes == (pre_session ? 0u : 1u));
    assert((result == 0) == !strcmp(scenario, "success"));
    return 0;
}
