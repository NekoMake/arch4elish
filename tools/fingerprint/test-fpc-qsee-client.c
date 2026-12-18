/* SPDX-License-Identifier: MIT */
/* Exercise the fpcenu client's sensor/hw_auth request layout with mock TEE calls. */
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
#include <pthread.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include "gatekeeper_protocol.h"

#define MOCK_SHM_COUNT 8
#define MOCK_SHM_SIZE 0xa000
static unsigned char memory[MOCK_SHM_COUNT][MOCK_SHM_SIZE];
static unsigned allocations, invocations, closes;
static unsigned keymaster_invocations, keymaster_opens, keymaster_closes;
static const char *scenario;
static uint32_t db_remaining, db_total;
static uint32_t db_read_offset, db_write_offset;
static uint32_t sensor_capture_count, sensor_arm_count, sensor_sleep_count;
static unsigned char mock_db[0x4000];
static char capture_irq_path[256];

static uint32_t u32_le_at(const void *base, size_t offset)
{
    uint32_t value;
    memcpy(&value, (const unsigned char *)base + offset, sizeof(value));
    return le32toh(value);
}
static void put_u32_le_at(void *base, size_t offset, uint32_t value)
{
    value = htole32(value);
    memcpy((unsigned char *)base + offset, &value, sizeof(value));
}
static void put_u64_le_at(void *base, size_t offset, uint64_t value)
{
    value = htole64(value);
    memcpy((unsigned char *)base + offset, &value, sizeof(value));
}
static void put_u32_be_at(void *base, size_t offset, uint32_t value)
{
    unsigned char *p = (unsigned char *)base + offset;
    p[0] = (unsigned char)(value >> 24);
    p[1] = (unsigned char)(value >> 16);
    p[2] = (unsigned char)(value >> 8);
    p[3] = (unsigned char)value;
}
static size_t cbor_head(unsigned char *out, unsigned major, uint64_t value)
{
    unsigned char prefix = (unsigned char)(major << 5);
    if (value < 24) {
        out[0] = (unsigned char)(prefix | value);
        return 1;
    }
    if (value <= 0xff) {
        out[0] = (unsigned char)(prefix | 24);
        out[1] = (unsigned char)value;
        return 2;
    }
    if (value <= 0xffff) {
        out[0] = (unsigned char)(prefix | 25);
        out[1] = (unsigned char)(value >> 8);
        out[2] = (unsigned char)value;
        return 3;
    }
    if (value <= 0xffffffffU) {
        out[0] = (unsigned char)(prefix | 26);
        put_u32_be_at(out, 1, (uint32_t)value);
        return 5;
    }
    out[0] = (unsigned char)(prefix | 27);
    for (unsigned i = 0; i < 8; i++)
        out[1 + i] = (unsigned char)(value >> (56 - i * 8));
    return 9;
}
static size_t cbor_uint(unsigned char *out, unsigned major, uint64_t value)
{
    return cbor_head(out, major, value);
}

static size_t cbor_bytes(unsigned char *out, const void *data, size_t len)
{
    size_t head = cbor_head(out, 2, len);
    memcpy(out + head, data, len);
    return head + len;
}

static uint32_t u32_le_buf(const void *base, size_t offset)
{
    uint32_t value;
    memcpy(&value, (const unsigned char *)base + offset, sizeof(value));
    return le32toh(value);
}

static int mock_open(const char *path, int flags, ...)
{
    if (strstr(path, "/irq_count"))
        return (int)syscall(SYS_openat, AT_FDCWD, path, flags, 0);
    (void)path; (void)flags;
    return 10;
}
static int mock_close(int fd)
{
    if (fd == 10 || (fd >= 100 && fd < 100 + MOCK_SHM_COUNT))
        return 0;
    return (int)syscall(SYS_close, fd);
}
static void *mock_mmap(void *a, size_t n, int p, int f, int fd, off_t o)
{
    (void)a; (void)n; (void)p; (void)f; (void)o;
    assert(fd >= 100 && fd < 100 + MOCK_SHM_COUNT);
    return memory[fd - 100];
}
static int mock_munmap(void *p, size_t n) { (void)p; (void)n; return 0; }

static uint32_t bulk_u32(size_t offset)
{
    return u32_le_at(memory[2], offset);
}
static void bulk_put_u64(size_t offset, uint64_t value)
{
    put_u64_le_at(memory[2], offset, value);
}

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
        assert(allocations < MOCK_SHM_COUNT && a->size <= MOCK_SHM_SIZE);
        a->id = (int32_t)allocations;
        return 100 + (int)allocations++;
    } else if (op == TEE_IOC_OPEN_SESSION) {
        struct tee_ioctl_buf_data *b = p;
        struct tee_ioctl_open_session_arg *a = (void *)(uintptr_t)b->buf_ptr;
        struct tee_ioctl_param *params = (void *)(a + 1);
        assert(a->num_params == 1);
        const char *name = (const char *)memory[params[0].c];
        if (!strcmp(name, "fpcenu")) {
            if (!strcmp(scenario, "missing-ta")) { errno = ENOENT; return -1; }
            a->session = 7;
        } else if (!strcmp(name, "keymaster64")) {
            keymaster_opens++;
            a->session = 77;
        } else {
            abort();
        }
    } else if (op == TEE_IOC_INVOKE) {
        struct tee_ioctl_buf_data *b = p;
        struct tee_ioctl_invoke_arg *a = (void *)(uintptr_t)b->buf_ptr;
        struct tee_ioctl_param *params = (void *)(a + 1);
        if (a->session == 77) {
            assert(a->num_params == 2);
            assert(params[0].c != params[1].c);
            unsigned char *request = memory[params[0].c];
            unsigned char *response = memory[params[1].c];
            keymaster_invocations++;
            uint32_t km_cmd = u32_le_buf(request, 0);
            if (km_cmd == 0x200U) {
                assert(params[0].b == 4);
                put_u32_le_at(response, 0, 0);
                put_u32_le_at(response, 4, 4);
                put_u32_le_at(response, 8, 1);
            } else if (km_cmd == 0x207U) {
                assert(params[0].b == 24);
                assert(u32_le_buf(request, 4) == 4 &&
                       u32_le_buf(request, 8) == 5 &&
                       u32_le_buf(request, 12) == 4 &&
                       u32_le_buf(request, 16) == 5 &&
                       u32_le_buf(request, 20) == 0);
                put_u32_le_at(response, 0, 0);
            } else if (km_cmd == 0x205U) {
                assert(params[0].b == 0x40);
                assert(u32_le_buf(request, 4) == 2);
                const unsigned char key_blob[3] = { 0xaa, 0xbb, 0xcc };
                put_u32_le_at(response, 0, 0);
                put_u32_le_at(response, 4, 12);
                put_u32_le_at(response, 8, sizeof(key_blob));
                memcpy(response + 12, key_blob, sizeof(key_blob));
            } else if (km_cmd == 0x21001U) {
                assert(!strcmp(scenario, "gatekeeper"));
                assert(params[0].b > 4 && request[4] == 0xa2);
                unsigned char *out = response + 8;
                unsigned char *cursor = out;
                const unsigned char handle[4] = { 0xde, 0xad, 0xbe, 0xef };
                cursor += cbor_uint(cursor, 5, 1);
                cursor += cbor_uint(cursor, 0, 6);
                cursor += cbor_bytes(cursor, handle, sizeof(handle));
                put_u32_le_at(response, 0, 0);
                put_u32_le_at(response, 4, (uint32_t)(cursor - out));
            } else if (km_cmd == 0x21002U) {
                assert(!strcmp(scenario, "gatekeeper"));
                assert(params[0].b > 4 && request[4] == 0xa0 + 4);
                unsigned char *out = response + 8;
                unsigned char *cursor = out;
                unsigned char hmac[32];
                for (unsigned i = 0; i < sizeof(hmac); i++)
                    hmac[i] = (unsigned char)i;
                cursor += cbor_uint(cursor, 5, 7);
                cursor += cbor_uint(cursor, 0, 11);
                cursor += cbor_uint(cursor, 0, 1);
                cursor += cbor_uint(cursor, 0, 4);
                cursor += cbor_uint(cursor, 0, 0x1122334455667788ULL);
                cursor += cbor_uint(cursor, 0, 12);
                cursor += cbor_uint(cursor, 0, 0x12345678ULL);
                cursor += cbor_uint(cursor, 0, 13);
                cursor += cbor_uint(cursor, 0, 0x0102030405060708ULL);
                cursor += cbor_uint(cursor, 0, 14);
                cursor += cbor_uint(cursor, 0, 2);
                cursor += cbor_uint(cursor, 0, 15);
                cursor += cbor_uint(cursor, 0, 0x0011223344556677ULL);
                cursor += cbor_uint(cursor, 0, 16);
                cursor += cbor_bytes(cursor, hmac, sizeof(hmac));
                put_u32_le_at(response, 0, 0);
                put_u32_le_at(response, 4, (uint32_t)(cursor - out));
            } else {
                abort();
            }
            return 0;
        }
        invocations++;
        assert(a->num_params == 4);
        assert(params[0].b == 64 && params[1].a == 64 &&
               params[1].b == 64 && params[2].a == 4 &&
               params[2].b == 4 && params[3].b == 4096);
        assert(bulk_u32(0x0) == 10 || bulk_u32(0x0) == 3 ||
               bulk_u32(0x0) == 11 || bulk_u32(0x0) == 4);
        uint32_t route = bulk_u32(0);
        uint32_t command = bulk_u32(4);
        uint32_t status = 0;
        if (route == 10 && command == 0) {
            assert(!strcmp(scenario, "auth-success") ||
                   !strcmp(scenario, "auth-status") ||
                   !strcmp(scenario, "auth-errors") ||
                   !strcmp(scenario, "capture") ||
                   !strcmp(scenario, "capture-sequence") ||
                   !strcmp(scenario, "keymaster") ||
                   !strcmp(scenario, "bio-ops"));
            status = 0;
        } else if (route == 10 && command == 1) {
            assert(!strcmp(scenario, "bio-ops") ||
                   !strcmp(scenario, "capture-sequence"));
            status = !strcmp(scenario, "capture-sequence") ? 1U : 0U;
        } else if (route == 10 && command == 2) {
            assert(!strcmp(scenario, "bio-ops") ||
                   !strcmp(scenario, "capture-sequence"));
            status = 0;
        } else if (route == 10 && command == 3) {
            assert(!strcmp(scenario, "bio-ops") ||
                   !strcmp(scenario, "capture-sequence"));
            if (!strcmp(scenario, "capture-sequence")) {
                sensor_arm_count++;
                int irq_fd = (int)syscall(SYS_openat, AT_FDCWD,
                                          capture_irq_path,
                                          O_WRONLY | O_TRUNC, 0);
                assert(irq_fd >= 0);
                char text[32];
                int length = snprintf(text, sizeof(text), "%u\n",
                                      5U + sensor_arm_count);
                assert(length > 0 && write(irq_fd, text, (size_t)length) == length);
                assert(syscall(SYS_close, irq_fd) == 0);
            }
            status = 0;
        } else if (route == 10 && command == 4) {
            if (!strcmp(scenario, "capture")) {
                assert(memory[2][8] == 1 && bulk_u32(12) == 0x11223344U &&
                       bulk_u32(20) == 0x55667788U);
                uint32_t detail = htole32(0x12345678U);
                memcpy(memory[2] + 16, &detail, 4);
            } else {
                assert(!strcmp(scenario, "capture-sequence"));
                sensor_capture_count++;
                uint32_t detail;
                if (memory[2][8] == 0) {
                    detail = htole32(0xfeedfaceU);
                    status = 0;
                } else {
                    assert(memory[2][8] == 1);
                    if (sensor_capture_count == 1) {
                        detail = htole32(0x1111U);
                        status = 1;
                    } else {
                        detail = htole32(0x12345678U);
                        status = 0;
                    }
                }
                memcpy(memory[2] + 16, &detail, 4);
            }
        } else if (route == 10 && command == 5) {
            assert(!strcmp(scenario, "capture") ||
                   !strcmp(scenario, "capture-sequence"));
            if (!strcmp(scenario, "capture-sequence"))
                sensor_sleep_count++;
            status = 0;
        } else if (route == 11 && command == 0) {
            assert(!strcmp(scenario, "db-flow") ||
                   !strcmp(scenario, "db-write") ||
                   !strcmp(scenario, "bio-ops"));
            status = 0;
        } else if (route == 11 && command == 1) {
            assert(!strcmp(scenario, "bio-ops"));
            status = 0;
        } else if (route == 11 && command == 2) {
            assert(!strcmp(scenario, "bio-ops"));
            uint32_t remaining = htole32(7);
            memcpy(memory[2] + 8, &remaining, 4);
            status = 6;
        } else if (route == 11 && command == 3) {
            assert(!strcmp(scenario, "bio-ops"));
            uint32_t fid = htole32(0x1234U);
            memcpy(memory[2] + 8, &fid, 4);
            status = 0;
        } else if (route == 11 && command == 4) {
            assert(!strcmp(scenario, "bio-ops"));
            uint32_t fields[7] = {
                0x5678U, 1, 2, 3, 4, 5, 6,
            };
            for (size_t i = 0; i < 7; i++) {
                uint32_t value = htole32(fields[i]);
                memcpy(memory[2] + 8 + i * 4, &value, 4);
            }
            status = 0;
        } else if (route == 11 && command == 5) {
            assert(!strcmp(scenario, "bio-ops"));
            uint32_t changed = htole32(1);
            memcpy(memory[2] + 8, &changed, 4);
            status = 0;
        } else if (route == 11 && command == 7) {
            assert(!strcmp(scenario, "bio-ops"));
            status = 0;
        } else if (route == 11 && command == 8) {
            assert(!strcmp(scenario, "bio-ops"));
            assert(bulk_u32(8) == 3);
            uint32_t count = htole32(2);
            memcpy(memory[2] + 8, &count, 4);
            uint32_t ids[2] = { htole32(0x11111111U), htole32(0x22222222U) };
            memcpy(memory[2] + 12, ids, sizeof(ids));
            status = 0;
        } else if (route == 11 && command == 9) {
            assert(!strcmp(scenario, "bio-ops"));
            assert(bulk_u32(8) == 0x99U);
            status = 0;
        } else if (route == 11 && command == 10) {
            assert(!strcmp(scenario, "bio-ops"));
            status = 0;
        } else if (route == 11 && command == 11) {
            assert(!strcmp(scenario, "bio-ops"));
            bulk_put_u64(16, 0x1122334455667788ULL);
            status = 0;
        } else if (route == 11 && command == 19) {
            assert(!strcmp(scenario, "bio-ops"));
            status = 0;
        } else if (route == 11 && command == 20) {
            assert(!strcmp(scenario, "bio-ops"));
            assert(bulk_u32(8) == 0xabcdefU);
            status = 0;
        } else if (route == 4 && command == 6) {
            assert(!strcmp(scenario, "db-flow") ||
                   !strcmp(scenario, "db-blob"));
            if (!strcmp(scenario, "db-flow"))
                db_total = 0x134;
            uint32_t size = htole32(db_total);
            memcpy(memory[2] + 8, &size, 4);
            status = 0;
        } else if (route == 4 && command == 14) {
            uint32_t mode = bulk_u32(12);
            uint32_t size = bulk_u32(16);
            assert(size != 0);
            if (!strcmp(scenario, "db-flow")) {
                assert(mode == 0 && size == 0x134U);
                db_remaining = db_total;
                db_read_offset = 0;
            } else if (!strcmp(scenario, "db-write")) {
                assert(mode == 1 && size == 0x50U);
                db_remaining = size;
            } else {
                assert(!strcmp(scenario, "db-blob"));
                if (mode == 0) {
                    assert(size == db_total);
                    db_remaining = db_total;
                    db_read_offset = 0;
                } else {
                    assert(mode == 1);
                    db_total = size;
                    db_remaining = size;
                    db_write_offset = 0;
                }
            }
            status = 0;
        } else if (route == 4 && command == 15) {
            assert(!strcmp(scenario, "db-flow") ||
                   !strcmp(scenario, "db-write") ||
                   !strcmp(scenario, "db-blob"));
            assert(db_remaining == 0);
            status = 0;
        } else if (route == 4 && command == 16) {
            assert(!strcmp(scenario, "db-flow") ||
                   !strcmp(scenario, "db-blob"));
            uint32_t count = bulk_u32(8);
            uint32_t copied = count < db_remaining ? count : db_remaining;
            for (uint32_t i = 0; i < copied; i++) {
                if (!strcmp(scenario, "db-blob"))
                    memory[2][12 + i] = mock_db[db_read_offset + i];
                else
                    memory[2][12 + i] =
                        (unsigned char)((db_read_offset + i) & 0xffU);
            }
            db_remaining -= copied;
            db_read_offset += copied;
            status = db_remaining;
        } else if (route == 4 && command == 17) {
            assert(!strcmp(scenario, "db-write") ||
                   !strcmp(scenario, "db-blob"));
            uint32_t count = bulk_u32(8);
            assert(count <= db_remaining);
            if (!strcmp(scenario, "db-blob")) {
                assert(db_write_offset + count <= sizeof(mock_db));
                memcpy(mock_db + db_write_offset, memory[2] + 12, count);
                db_write_offset += count;
            } else {
                for (uint32_t i = 0; i < count; i++) {
                    assert(memory[2][12 + i] ==
                           (unsigned char)(((0x50U - db_remaining) + i + 0x30U) &
                                           0xffU));
                }
            }
            db_remaining -= count;
            status = db_remaining;
        } else if (route == 3 && command == 5) {
            if (!strcmp(scenario, "keymaster")) {
                assert(bulk_u32(8) == 3);
                const uint8_t expected[] = { 0xaa, 0xbb, 0xcc };
                assert(!memcmp(memory[2] + 12, expected, sizeof(expected)));
                status = 0;
            } else {
                assert(!strcmp(scenario, "auth-success") ||
                       !strcmp(scenario, "auth-status"));
                assert(bulk_u32(8) == 3);
                const uint8_t expected[] = { 0x11, 0x22, 0x33 };
                assert(!memcmp(memory[2] + 12, expected, sizeof(expected)));
                status = !strcmp(scenario, "auth-status") ? 0xe853802cu : 0u;
            }
        } else if (route == 3 && command == 1) {
            assert(!strcmp(scenario, "hw-auth"));
            assert(bulk_u32(8) == 0x05060708U &&
                   bulk_u32(12) == 0x01020304U);
            status = 0;
        } else if (route == 3 && command == 4) {
            assert(!strcmp(scenario, "hw-auth"));
            assert(bulk_u32(8) == 69);
            for (uint32_t i = 0; i < 69; i++)
                memory[2][12 + i] = (unsigned char)(0xa0U + i);
            status = 0;
        } else if (route == 3 && command == 6) {
            assert(!strcmp(scenario, "hw-auth"));
            assert(memory[2][8] == 1);
            status = 0xe8a34066U;
        } else if (route == 3 && command == 2) {
            assert(bulk_u32(8) == 0);
            bulk_put_u64(8, 0x1122334455667788ULL);
            status = !strcmp(scenario, "auth-status") ? 1062u : 0u;
        } else if (route == 3 && command == 3) {
            assert(bulk_u32(8) == 69);
            assert(memory[2][12] == 0x5a && memory[2][12 + 68] == 0xa5);
            status = !strcmp(scenario, "auth-status") ? 0xe8a3407cu : 0u;
        } else {
            abort();
        }
        status = htole32(status);
        memcpy(memory[1] + 64, &status, 4);
    } else if (op == TEE_IOC_CLOSE_SESSION) {
        struct tee_ioctl_close_session_arg *a = p;
        if (a->session == 77)
            keymaster_closes++;
        else {
            assert(a->session == 7);
            closes++;
        }
    } else {
        abort();
    }
    return 0;
}

#define open mock_open
#define close mock_close
#define mmap mock_mmap
#define munmap mock_munmap
#define ioctl mock_ioctl
#include "fpc-qsee-client.c"
#undef open
#undef close
#undef mmap
#undef munmap
#undef ioctl

int main(int argc, char **argv)
{
    assert(argc == 2);
    scenario = argv[1];
    struct fpc_qsee *ctx = NULL;
    int ret = fpc_qsee_open("/dev/tee0", "fpcenu", &ctx);

    if (!strcmp(scenario, "wrong-tee")) {
        assert(ret == -ENODEV && !ctx);
        assert(allocations == 0 && invocations == 0 && closes == 0);
        return 0;
    }
    if (!strcmp(scenario, "missing-ta")) {
        assert(ret == -ENOENT && !ctx);
        assert(allocations == 3 && invocations == 0 && closes == 0);
        return 0;
    }
    assert(ret == 0 && ctx);

    if (!strcmp(scenario, "capture")) {
        int32_t status = 0;
        assert(fpc_qsee_sensor_init(ctx, &status) == 0 && status == 0);
        uint32_t detail = 0;
        assert(fpc_qsee_sensor_capture(ctx, 1, 0x11223344U, 0x55667788U,
                                       &detail, &status) == 0);
        assert(status == 0 && detail == 0x12345678U);
        assert(fpc_qsee_sensor_deep_sleep(ctx, &status) == 0 && status == 0);
        assert(invocations == 3);
        assert(fpc_qsee_close(ctx) == 0);
        return 0;
    }

    if (!strcmp(scenario, "bio-ops")) {
        int32_t status = 0;
        assert(fpc_qsee_sensor_command(ctx, FPC_SENSOR_INIT, &status) == 0 &&
               status == 0);
        assert(fpc_qsee_sensor_check_finger_lost(ctx, &status) == 0 &&
               status == 0);
        assert(fpc_qsee_sensor_wakeup_setup(ctx, 1, &status) == 0 &&
               status == 0);
        assert(fpc_qsee_sensor_wakeup_setup(ctx, 0, &status) == 0 &&
               status == 0);
        assert(fpc_qsee_bio_init(ctx, &status) == 0 && status == 0);
        assert(fpc_qsee_bio_begin_enroll(ctx, &status) == 0 && status == 0);
        uint32_t remaining = 0;
        assert(fpc_qsee_bio_enroll(ctx, &remaining, &status) == 0);
        assert(status == 6 && remaining == 7);
        uint32_t finger_id = 0;
        assert(fpc_qsee_bio_end_enroll(ctx, &finger_id, &status) == 0);
        assert(status == 0 && finger_id == 0x1234U);
        struct fpc_identify_stats stats = { 0 };
        assert(fpc_qsee_bio_identify(ctx, &finger_id, &stats, &status) == 0);
        assert(status == 0 && finger_id == 0x5678U);
        assert(stats.coverage == 1 && stats.quality == 2 &&
               stats.covered_zones == 3 && stats.is_finger == 4 &&
               stats.template_utilization == 5 && stats.template_index == 6);
        int changed = 0;
        assert(fpc_qsee_bio_update_template(ctx, &changed, &status) == 0);
        assert(status == 0 && changed == 1);
        assert(fpc_qsee_bio_load_empty_db(ctx, &status) == 0 && status == 0);
        uint32_t ids[3] = { 0 };
        size_t count = 3;
        assert(fpc_qsee_bio_enumerate_ids(ctx, ids, &count, &status) == 0);
        assert(status == 0 && count == 2 && ids[0] == 0x11111111U &&
               ids[1] == 0x22222222U);
        count = FPC_QSEE_MAX_TEMPLATES + 1;
        assert(fpc_qsee_bio_enumerate_ids(ctx, ids, &count, &status) ==
               -EINVAL);
        assert(fpc_qsee_bio_delete(ctx, 0, &status) == -EINVAL);
        assert(fpc_qsee_bio_delete(ctx, 0x99, &status) == 0 && status == 0);
        assert(fpc_qsee_bio_store_indices(ctx, &status) == 0 && status == 0);
        uint64_t database_id = 0;
        assert(fpc_qsee_bio_get_database_id(ctx, &database_id, &status) == 0);
        assert(status == 0 && database_id == 0x1122334455667788ULL);
        assert(fpc_qsee_bio_load_instance_data(ctx, &status) == 0 &&
               status == 0);
        assert(fpc_qsee_bio_set_gid(ctx, 0xabcdefU, &status) == 0 &&
               status == 0);
        assert(invocations == 17);
        assert(fpc_qsee_close(ctx) == 0);
        return 0;
    }

    if (!strcmp(scenario, "irq-wait")) {
        char directory[] = "/tmp/fpc-irq-test-XXXXXX";
        assert(mkdtemp(directory) != NULL);
        char path[256];
        assert(snprintf(path, sizeof(path), "%s/irq_count", directory) > 0);
        int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0600);
        assert(fd >= 0);
        assert(write(fd, "42\n", 3) == 3);
        assert(close(fd) == 0);
        uint64_t count = 0;
        assert(fpc_qsee_sysfs_read_irq_count(directory, &count) == 0);
        assert(count == 42);
        uint64_t baseline = 41;
        assert(fpc_qsee_sysfs_wait_irq(ctx, directory, &baseline, 0) == 0);
        assert(baseline == 42);
        baseline = 42;
        assert(fpc_qsee_sysfs_wait_irq(ctx, directory, &baseline, 0) ==
               -ETIMEDOUT);
        assert(baseline == 42);
        assert(fpc_qsee_sysfs_wait_irq(ctx, directory, &baseline, 20) ==
               -ETIMEDOUT);
        fpc_qsee_cancel(ctx);
        assert(fpc_qsee_sysfs_wait_irq(ctx, directory, &baseline, 100) ==
               -ECANCELED);
        fpc_qsee_clear_cancel(ctx);
        assert(fpc_qsee_sysfs_read_irq_count("/nonexistent", &count) < 0);
        assert(fpc_qsee_close(ctx) == 0);
        assert(unlink(path) == 0);
        assert(rmdir(directory) == 0);
        return 0;
    }

    if (!strcmp(scenario, "db-flow")) {
        int32_t status = 0;
        assert(fpc_qsee_bio_init(ctx, &status) == 0 && status == 0);
        uint32_t size = 0;
        assert(fpc_qsee_db_get_size(ctx, &size, &status) == 0);
        assert(status == 0 && size == 0x134U);
        assert(fpc_qsee_db_open(ctx, 2, size, &status) == -EINVAL);
        uint8_t output[0x134] = { 0 };
        uint32_t remaining = 0;
        assert(fpc_qsee_db_open(ctx, 0, size, &status) == 0 && status == 0);
        assert(fpc_qsee_db_read(ctx, NULL, 4, &remaining, &status) == -EINVAL);
        assert(fpc_qsee_db_read(ctx, output, 0, &remaining, &status) == -EINVAL);
        assert(fpc_qsee_db_read(ctx, output, 0x100, &remaining, &status) == 0);
        assert(status == 0x34 && remaining == 0x34);
        for (uint32_t i = 0; i < 0x100; i++)
            assert(output[i] == (uint8_t)(i & 0xffU));
        assert(fpc_qsee_db_read(ctx, output + 0x100, 0x34, &remaining,
                                &status) == 0);
        assert(status == 0 && remaining == 0);
        for (uint32_t i = 0; i < 0x34; i++)
            assert(output[0x100 + i] == (uint8_t)((0x100 + i) & 0xffU));
        assert(fpc_qsee_db_close(ctx, &status) == 0 && status == 0);
        assert(fpc_qsee_close(ctx) == 0);
        return 0;
    }

    if (!strcmp(scenario, "db-write")) {
        int32_t status = 0;
        assert(fpc_qsee_bio_init(ctx, &status) == 0 && status == 0);
        assert(fpc_qsee_db_open(ctx, 1, 0x50, &status) == 0 && status == 0);
        uint8_t input[0x50];
        for (uint32_t i = 0; i < sizeof(input); i++)
            input[i] = (uint8_t)(i + 0x30U);
        uint32_t remaining = 0;
        assert(fpc_qsee_db_write(ctx, input, 0x30, &remaining, &status) == 0);
        assert(status == 0x20 && remaining == 0x20);
        assert(fpc_qsee_db_write(ctx, input + 0x30, 0x20, &remaining,
                                 &status) == 0);
        assert(status == 0 && remaining == 0);
        assert(fpc_qsee_db_close(ctx, &status) == 0 && status == 0);
        assert(fpc_qsee_close(ctx) == 0);
        return 0;
    }

    if (!strcmp(scenario, "keymaster")) {
        int32_t status = 0;
        assert(fpc_qsee_sensor_init(ctx, &status) == 0 && status == 0);
        assert(fpc_qsee_keymaster_open(ctx) == 0);
        assert(keymaster_opens == 1 && keymaster_invocations == 2);
        assert(fpc_qsee_keymaster_open(ctx) == 0);
        assert(keymaster_opens == 1 && keymaster_invocations == 2);
        void *blob = NULL;
        size_t blob_size = 0;
        assert(fpc_qsee_keymaster_get_auth_token_key(ctx, &blob, &blob_size) ==
               0);
        const uint8_t expected_blob[3] = { 0xaa, 0xbb, 0xcc };
        assert(blob && blob_size == sizeof(expected_blob));
        assert(!memcmp(blob, expected_blob, sizeof(expected_blob)));
        free(blob);
        assert(fpc_qsee_keymaster_get_auth_token_key(ctx, NULL, &blob_size) ==
               -EINVAL);
        assert(fpc_qsee_hw_auth_initialize(ctx, &status) == 0 && status == 0);
        assert(keymaster_invocations == 4 && invocations == 2);
        assert(fpc_qsee_close(ctx) == 0);
        assert(closes == 1 && keymaster_closes == 1);
        return 0;
    }

    if (!strcmp(scenario, "gatekeeper")) {
        uint8_t password[32];
        for (unsigned i = 0; i < sizeof(password); i++)
            password[i] = (uint8_t)(i + 1);
        void *handle = NULL;
        size_t handle_size = 0;
        uint32_t retry = 0;
        assert(fpc_qsee_gatekeeper_enroll(ctx, 0x12345678U, NULL, 0, NULL, 0,
                                          password, sizeof(password), &handle,
                                          &handle_size, &retry) == 0);
        const uint8_t expected_handle[4] = { 0xde, 0xad, 0xbe, 0xef };
        assert(retry == 0 && handle && handle_size == sizeof(expected_handle));
        assert(!memcmp(handle, expected_handle, sizeof(expected_handle)));
        assert(keymaster_opens == 1 && keymaster_invocations == 3);
        struct gatekeeper_hw_auth_token token;
        assert(fpc_qsee_gatekeeper_verify(ctx, 0x12345678U,
                                          0x1122334455667788ULL,
                                          handle, handle_size,
                                          password, sizeof(password),
                                          &token, &retry) == 0);
        assert(retry == 0 && token.bytes[0] == 1);
        uint64_t value = 0;
        memcpy(&value, token.bytes + 1, 8);
        assert(le64toh(value) == 0x1122334455667788ULL);
        memcpy(&value, token.bytes + 9, 8);
        assert(le64toh(value) == 0x12345678ULL);
        memcpy(&value, token.bytes + 17, 8);
        assert(le64toh(value) == 0x0102030405060708ULL);
        uint32_t auth_type = 0;
        memcpy(&auth_type, token.bytes + 25, 4);
        assert(le32toh(auth_type) == 2);
        memcpy(&value, token.bytes + 29, 8);
        assert(le64toh(value) == 0x0011223344556677ULL);
        for (unsigned i = 0; i < 32; i++)
            assert(token.bytes[37 + i] == (uint8_t)i);
        assert(keymaster_invocations == 4);
        free(handle);
        assert(fpc_qsee_close(ctx) == 0);
        assert(closes == 1 && keymaster_closes == 1);
        return 0;
    }

    if (!strcmp(scenario, "db-blob")) {
        db_total = 0x2000;
        for (uint32_t i = 0; i < db_total; i++)
            mock_db[i] = (uint8_t)((i * 37U + 11U) & 0xffU);
        uint8_t expected[0x2000];
        memcpy(expected, mock_db, sizeof(expected));
        int32_t status = 0;
        void *blob = NULL;
        size_t blob_size = 0;
        assert(fpc_qsee_db_store_blob(ctx, &blob, &blob_size, &status) == 0);
        assert(status == 0 && blob && blob_size == sizeof(expected));
        assert(!memcmp(blob, expected, sizeof(expected)));
        memset(mock_db, 0, sizeof(mock_db));
        assert(fpc_qsee_db_load_blob(ctx, blob, blob_size, &status) == 0);
        assert(status == 0);
        assert(!memcmp(mock_db, expected, sizeof(expected)));
        free(blob);
        assert(fpc_qsee_db_load_blob(ctx, NULL, 1, &status) == -EINVAL);
        assert(fpc_qsee_db_load_blob(ctx, expected, 0, &status) == -EINVAL);
        assert(fpc_qsee_db_store_blob(ctx, NULL, &blob_size, &status) ==
               -EINVAL);
        assert(fpc_qsee_db_store_blob(ctx, &blob, NULL, &status) == -EINVAL);
        assert(invocations == 11);
        assert(fpc_qsee_close(ctx) == 0);
        assert(closes == 1);
        return 0;
    }

    if (!strcmp(scenario, "hw-auth")) {
        int32_t status = 0;
        assert(fpc_qsee_hw_auth_set_challenge(ctx, 0x0102030405060708ULL,
                                              &status) == 0);
        assert(status == 0);
        uint8_t hat[69] = { 0 };
        assert(fpc_qsee_hw_auth_get_result(ctx, hat, 68, &status) == -EINVAL);
        assert(fpc_qsee_hw_auth_get_result(ctx, hat, sizeof(hat), &status) ==
               0);
        assert(status == 0);
        for (unsigned i = 0; i < sizeof(hat); i++)
            assert(hat[i] == (uint8_t)(0xa0U + i));
        assert(fpc_qsee_hw_auth_set_token_validation(ctx, 1, &status) == 0);
        assert(status == (int32_t)0xe8a34066U);
        assert(invocations == 3);
        assert(fpc_qsee_close(ctx) == 0);
        assert(closes == 1);
        return 0;
    }

    if (!strcmp(scenario, "capture-sequence")) {
        char directory[] = "/tmp/fpc-capture-test-XXXXXX";
        assert(mkdtemp(directory) != NULL);
        assert(snprintf(capture_irq_path, sizeof(capture_irq_path),
                        "%s/irq_count", directory) > 0);
        int fd = (int)syscall(SYS_openat, AT_FDCWD, capture_irq_path,
                              O_WRONLY | O_CREAT | O_TRUNC, 0600);
        assert(fd >= 0);
        assert(write(fd, "5\n", 2) == 2);
        assert(syscall(SYS_close, fd) == 0);
        int32_t status = 0;
        assert(fpc_qsee_sensor_init(ctx, &status) == 0 && status == 0);
        uint32_t detail = 0;
        int ret = fpc_qsee_sensor_capture_sequence(ctx, directory, 1, 1000,
                                                   &detail);
        assert(ret == 0 && detail == 0x12345678U);
        assert(sensor_arm_count == 2 && sensor_capture_count == 2 &&
               sensor_sleep_count == 1);
        ret = fpc_qsee_sensor_capture_sequence(ctx, NULL, 0, 1000, &detail);
        assert(ret == 0 && detail == 0xfeedfaceU);
        assert(sensor_capture_count == 3 && sensor_sleep_count == 2);
        assert(fpc_qsee_sensor_capture_sequence(ctx, NULL, 1, 100, NULL) ==
               -EINVAL);
        /* A pending IRQ must not bypass cancellation. This path previously
         * spun forever when re-arming the sensor produced immediate edges. */
        unsigned int before_cancel = invocations;
        fpc_qsee_cancel(ctx);
        uint64_t stale_count = 0;
        assert(fpc_qsee_sysfs_wait_irq(ctx, directory, &stale_count, 100) ==
               -ECANCELED);
        assert(fpc_qsee_sensor_wait_finger_lost(ctx, directory, 100) ==
               -ECANCELED);
        assert(fpc_qsee_sensor_capture_sequence(ctx, directory, 1, 100,
                                                &detail) == -ECANCELED);
        assert(invocations == before_cancel);
        assert(fpc_qsee_close(ctx) == 0);
        assert(unlink(capture_irq_path) == 0);
        assert(rmdir(directory) == 0);
        return 0;
    }

    if (!strcmp(scenario, "auth-errors")) {
        uint8_t blob[3] = { 1, 2, 3 };
        uint8_t hat[69] = { 0 };
        int32_t status = 0;
        assert(fpc_qsee_hw_auth_unwrap_token_key(ctx, NULL, 3, &status) == -EINVAL);
        assert(fpc_qsee_hw_auth_unwrap_token_key(ctx, blob, 0, &status) == -EINVAL);
        uint8_t huge[FPC_QSEE_MAX_PAYLOAD + 1] = { 0 };
        assert(fpc_qsee_hw_auth_unwrap_token_key(ctx, huge, sizeof(huge), &status) == -EINVAL);
        assert(fpc_qsee_hw_auth_get_enrollment_challenge(ctx, NULL, &status) == -EINVAL);
        assert(fpc_qsee_hw_auth_authorize_enrollment(ctx, hat, 68, &status) == -EINVAL);
        assert(fpc_qsee_hw_auth_authorize_enrollment(ctx, hat, 70, &status) == -EINVAL);
        assert(fpc_qsee_invoke(ctx, 10, 0, NULL, 1, NULL, 0, &status) == -EINVAL);
        assert(fpc_qsee_invoke(ctx, 10, 0, blob, 3, NULL, 1, &status) == -EINVAL);
        assert(fpc_qsee_invoke(ctx, 10, 0, huge, sizeof(huge), NULL, 0, &status) == -EINVAL);
        assert(fpc_qsee_sensor_init(ctx, &status) == 0);
        assert(status == 0 && invocations == 1);
        assert(fpc_qsee_close(ctx) == 0);
        assert(closes == 1);
        return 0;
    }

    int32_t status = 0;
    assert(fpc_qsee_sensor_init(ctx, &status) == 0 && status == 0);

    const uint8_t blob[] = { 0x11, 0x22, 0x33 };
    ret = fpc_qsee_hw_auth_unwrap_token_key(ctx, blob, sizeof(blob), &status);
    assert(ret == 0);
    if (!strcmp(scenario, "auth-status"))
        assert(status == (int32_t)0xe853802cu);
    else
        assert(status == 0);

    uint64_t challenge = 0;
    ret = fpc_qsee_hw_auth_get_enrollment_challenge(ctx, &challenge, &status);
    assert(ret == 0 && challenge == 0x1122334455667788ULL);
    if (!strcmp(scenario, "auth-status"))
        assert(status == 1062);
    else
        assert(status == 0);

    uint8_t hat[69] = { 0 };
    hat[0] = 0x5a;
    hat[68] = 0xa5;
    ret = fpc_qsee_hw_auth_authorize_enrollment(ctx, hat, sizeof(hat), &status);
    assert(ret == 0);
    if (!strcmp(scenario, "auth-status"))
        assert(status == (int32_t)0xe8a3407cu);
    else
        assert(status == 0);

    assert(invocations == 4);
    assert(fpc_qsee_close(ctx) == 0);
    assert(closes == 1);
    return 0;
}
