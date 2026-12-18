/* SPDX-License-Identifier: MIT */
/* Minimal client for the elish fpcenu TA over the generic QSEECOM TEE ABI. */
#define _GNU_SOURCE
#include "fpc-qsee-client.h"
#include "gatekeeper_client.h"
#include "gatekeeper_protocol.h"

#include <endian.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/tee.h>
#include <limits.h>
#include <poll.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>

enum {
    QSEECOM_IMPL_ID = 5,
    KEYMASTER_GET_VERSION = 0x200U,
    KEYMASTER_GET_AUTH_TOKEN_KEY = 0x205U,
    KEYMASTER_SET_VERSION = 0x207U,
    KEYMASTER_SHARED_SIZE = 0xa000U,
};

struct shared_memory {
    void *data;
    size_t size;
    int id;
};

struct fpc_qsee {
    int fd;
    uint32_t session;
    int session_open;
    struct shared_memory name;
    struct shared_memory message;
    struct shared_memory bulk;
    /* keymaster64 session, allocated lazily on first Gatekeeper use. */
    uint32_t km_session;
    int km_session_open;
    struct shared_memory km_name;
    struct shared_memory km_req;
    struct shared_memory km_rsp;
    atomic_bool cancelled;
};

static void secure_clear(void *data, size_t size)
{
    volatile uint8_t *bytes = data;
    while (size--)
        *bytes++ = 0;
}

static int allocate_shared(int fd, size_t size, struct shared_memory *shm)
{
    struct tee_ioctl_shm_alloc_data arg = { .size = size };
    int memfd = ioctl(fd, TEE_IOC_SHM_ALLOC, &arg);
    if (memfd < 0)
        return -errno;
    void *p = mmap(NULL, arg.size, PROT_READ | PROT_WRITE, MAP_SHARED,
                   memfd, 0);
    int saved = errno;
    close(memfd);
    if (p == MAP_FAILED)
        return -saved;
    memset(p, 0, arg.size);
    *shm = (struct shared_memory){
        .data = p,
        .size = arg.size,
        .id = arg.id,
    };
    return 0;
}

static void release_shared(struct shared_memory *shm)
{
    if (shm->data)
        munmap(shm->data, shm->size);
    *shm = (struct shared_memory){ 0 };
}

static void put32(void *base, size_t offset, uint32_t value)
{
    value = htole32(value);
    memcpy((char *)base + offset, &value, sizeof(value));
}

static void put64(void *base, size_t offset, uint64_t value)
{
    value = htole64(value);
    memcpy((char *)base + offset, &value, sizeof(value));
}

static uint32_t get32(const void *base, size_t offset)
{
    uint32_t value;
    memcpy(&value, (const char *)base + offset, sizeof(value));
    return le32toh(value);
}

static uint64_t get64(const void *base, size_t offset)
{
    uint64_t value;
    memcpy(&value, (const char *)base + offset, sizeof(value));
    return le64toh(value);
}

int fpc_qsee_open(const char *device, const char *ta_name,
                  struct fpc_qsee **out)
{
    if (!device || !ta_name || !out)
        return -EINVAL;
    *out = NULL;
    size_t ta_name_len = strlen(ta_name) + 1;
    if (ta_name_len > FPC_QSEE_MESSAGE_SIZE)
        return -ENAMETOOLONG;

    struct fpc_qsee *ctx = calloc(1, sizeof(*ctx));
    if (!ctx)
        return -ENOMEM;
    ctx->fd = open(device, O_RDWR | O_CLOEXEC);
    if (ctx->fd < 0) {
        int ret = -errno;
        free(ctx);
        return ret;
    }

    int ret = 0;
    struct tee_ioctl_version_data version = { 0 };
    if (ioctl(ctx->fd, TEE_IOC_VERSION, &version) < 0) {
        ret = -errno;
        goto fail;
    }
    if (version.impl_id != QSEECOM_IMPL_ID) {
        ret = -ENODEV;
        goto fail;
    }

    ret = allocate_shared(ctx->fd, FPC_QSEE_MESSAGE_SIZE, &ctx->name);
    if (ret)
        goto fail;
    ret = allocate_shared(ctx->fd, FPC_QSEE_BULK_SIZE, &ctx->message);
    if (ret)
        goto fail;
    ret = allocate_shared(ctx->fd, FPC_QSEE_BULK_SIZE, &ctx->bulk);
    if (ret)
        goto fail;
    memcpy(ctx->name.data, ta_name, ta_name_len);

    struct {
        struct tee_ioctl_open_session_arg arg;
        struct tee_ioctl_param param[1];
    } open_req = { 0 };
    open_req.arg.num_params = 1;
    open_req.param[0] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_INPUT,
        .b = ta_name_len,
        .c = (uint32_t)ctx->name.id,
    };
    struct tee_ioctl_buf_data buf = {
        .buf_ptr = (uintptr_t)&open_req,
        .buf_len = sizeof(open_req),
    };
    if (ioctl(ctx->fd, TEE_IOC_OPEN_SESSION, &buf) < 0) {
        ret = -errno;
        goto fail;
    }
    if (open_req.arg.ret) {
        ret = -EIO;
        goto fail;
    }
    ctx->session = open_req.arg.session;
    ctx->session_open = 1;
    atomic_init(&ctx->cancelled, false);
    *out = ctx;
    return 0;

fail:
    release_shared(&ctx->bulk);
    release_shared(&ctx->message);
    release_shared(&ctx->name);
    close(ctx->fd);
    free(ctx);
    return ret;
}

int fpc_qsee_close(struct fpc_qsee *ctx)
{
    if (!ctx)
        return 0;
    int ret = 0;
    if (ctx->km_session_open) {
        struct tee_ioctl_close_session_arg arg = { .session = ctx->km_session };
        if (ioctl(ctx->fd, TEE_IOC_CLOSE_SESSION, &arg) < 0 && !ret)
            ret = -errno;
        ctx->km_session_open = 0;
    }
    release_shared(&ctx->km_rsp);
    release_shared(&ctx->km_req);
    release_shared(&ctx->km_name);
    if (ctx->session_open) {
        struct tee_ioctl_close_session_arg arg = { .session = ctx->session };
        if (ioctl(ctx->fd, TEE_IOC_CLOSE_SESSION, &arg) < 0 && !ret)
            ret = -errno;
    }
    release_shared(&ctx->bulk);
    release_shared(&ctx->message);
    release_shared(&ctx->name);
    close(ctx->fd);
    free(ctx);
    return ret;
}

/* Send a two-memref request to an already-open TEE session. */
static int invoke_memref(int fd, uint32_t session,
                         const struct shared_memory *request, size_t request_len,
                         const struct shared_memory *response, size_t response_len)
{
    if (!request || !response || request_len > request->size ||
        response_len > response->size)
        return -EINVAL;
    struct {
        struct tee_ioctl_invoke_arg arg;
        struct tee_ioctl_param param[2];
    } invoke_req = { 0 };
    invoke_req.arg.session = session;
    invoke_req.arg.num_params = 2;
    invoke_req.param[0] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_INPUT,
        .b = request_len,
        .c = (uint32_t)request->id,
    };
    invoke_req.param[1] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_OUTPUT,
        .b = response_len,
        .c = (uint32_t)response->id,
    };
    struct tee_ioctl_buf_data buf = {
        .buf_ptr = (uintptr_t)&invoke_req,
        .buf_len = sizeof(invoke_req),
    };
    if (ioctl(fd, TEE_IOC_INVOKE, &buf) < 0)
        return -errno;
    if (invoke_req.arg.ret)
        return -EIO;
    return 0;
}

static void keymaster_close_locked(struct fpc_qsee *ctx)
{
    if (ctx->km_session_open) {
        struct tee_ioctl_close_session_arg arg = { .session = ctx->km_session };
        (void)ioctl(ctx->fd, TEE_IOC_CLOSE_SESSION, &arg);
        ctx->km_session_open = 0;
    }
    release_shared(&ctx->km_rsp);
    release_shared(&ctx->km_req);
    release_shared(&ctx->km_name);
}

static int keymaster_invoke_locked(struct fpc_qsee *ctx,
                                   const void *request, size_t request_len,
                                   size_t response_len)
{
    if (!ctx || !request || !request_len ||
        request_len > ctx->km_req.size ||
        response_len > ctx->km_rsp.size)
        return -EINVAL;
    memset(ctx->km_req.data, 0, ctx->km_req.size);
    memset(ctx->km_rsp.data, 0, ctx->km_rsp.size);
    memcpy(ctx->km_req.data, request, request_len);
    return invoke_memref(ctx->fd, ctx->km_session, &ctx->km_req, request_len,
                         &ctx->km_rsp, response_len);
}

static int keymaster_check_status(struct fpc_qsee *ctx)
{
    int32_t status = (int32_t)get32(ctx->km_rsp.data, 0);
    if (!status)
        return 0;
    return status < 0 ? status : -EIO;
}

int fpc_qsee_keymaster_open(struct fpc_qsee *ctx)
{
    if (!ctx)
        return -EINVAL;
    if (ctx->km_session_open)
        return 0;

    int ret = allocate_shared(ctx->fd, 64, &ctx->km_name);
    if (ret)
        goto fail;
    ret = allocate_shared(ctx->fd, KEYMASTER_SHARED_SIZE, &ctx->km_req);
    if (ret)
        goto fail;
    ret = allocate_shared(ctx->fd, KEYMASTER_SHARED_SIZE, &ctx->km_rsp);
    if (ret)
        goto fail;
    memcpy(ctx->km_name.data, "keymaster64", sizeof("keymaster64"));

    struct {
        struct tee_ioctl_open_session_arg arg;
        struct tee_ioctl_param param[1];
    } open_req = { 0 };
    open_req.arg.num_params = 1;
    open_req.param[0] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_INPUT,
        .b = sizeof("keymaster64"),
        .c = (uint32_t)ctx->km_name.id,
    };
    struct tee_ioctl_buf_data buf = {
        .buf_ptr = (uintptr_t)&open_req,
        .buf_len = sizeof(open_req),
    };
    if (ioctl(ctx->fd, TEE_IOC_OPEN_SESSION, &buf) < 0) {
        ret = -errno;
        goto fail;
    }
    if (open_req.arg.ret) {
        ret = -EIO;
        goto fail;
    }
    ctx->km_session = open_req.arg.session;
    ctx->km_session_open = 1;

    /* KeymasterUtils requires GET_VERSION followed by SET_VERSION {4,5}. */
    uint8_t request[24] = { 0 };
    put32(request, 0, KEYMASTER_GET_VERSION);
    ret = keymaster_invoke_locked(ctx, request, 4, 0x100);
    if (!ret)
        ret = keymaster_check_status(ctx);
    if (ret)
        goto fail;
    memset(request, 0, sizeof(request));
    put32(request, 0, KEYMASTER_SET_VERSION);
    put32(request, 4, 4);
    put32(request, 8, 5);
    put32(request, 12, 4);
    put32(request, 16, 5);
    put32(request, 20, 0);
    ret = keymaster_invoke_locked(ctx, request, sizeof(request), 0x100);
    if (!ret)
        ret = keymaster_check_status(ctx);
    secure_clear(request, sizeof(request));
    if (!ret)
        return 0;

fail:
    keymaster_close_locked(ctx);
    return ret;
}

static int keymaster_send(void *context,
                          const void *request, size_t request_size,
                          void *response, size_t response_size,
                          size_t *response_out)
{
    struct fpc_qsee *ctx = context;
    if (!ctx || !request || !request_size || !response || !response_size ||
        !response_out)
        return -EINVAL;
    int ret = fpc_qsee_keymaster_open(ctx);
    if (ret)
        return ret;
    if (request_size > ctx->km_req.size || response_size > ctx->km_rsp.size)
        return -E2BIG;
    ret = keymaster_invoke_locked(ctx, request, request_size, response_size);
    if (!ret) {
        memcpy(response, ctx->km_rsp.data, response_size);
        *response_out = response_size;
    }
    return ret;
}

int fpc_qsee_keymaster_get_auth_token_key(struct fpc_qsee *ctx,
                                          void **blob, size_t *blob_size)
{
    if (!ctx || !blob || !blob_size)
        return -EINVAL;
    *blob = NULL;
    *blob_size = 0;
    int ret = fpc_qsee_keymaster_open(ctx);
    if (ret)
        return ret;
    uint8_t request[0x40] = { 0 };
    put32(request, 0, KEYMASTER_GET_AUTH_TOKEN_KEY);
    put32(request, 4, 2);
    ret = keymaster_invoke_locked(ctx, request, sizeof(request), 0x400);
    secure_clear(request, sizeof(request));
    if (ret)
        goto out;
    int32_t status = (int32_t)get32(ctx->km_rsp.data, 0);
    uint32_t offset = get32(ctx->km_rsp.data, 4);
    uint32_t size = get32(ctx->km_rsp.data, 8);
    if (status) {
        ret = status < 0 ? status : -EIO;
        goto out;
    }
    if (!size || offset > 0x400 || size > 0x400 - offset) {
        ret = -EBADMSG;
        goto out;
    }
    void *copy = malloc(size);
    if (!copy) {
        ret = -ENOMEM;
        goto out;
    }
    memcpy(copy, (const char *)ctx->km_rsp.data + offset, size);
    *blob = copy;
    *blob_size = size;
    ret = 0;
out:
    secure_clear(ctx->km_rsp.data, ctx->km_rsp.size);
    return ret;
}

int fpc_qsee_gatekeeper_enroll(struct fpc_qsee *ctx, uint32_t user_id,
                               const void *current_handle,
                               size_t current_handle_size,
                               const void *current_password,
                               size_t current_password_size,
                               const void *desired_password,
                               size_t desired_password_size,
                               void **new_handle, size_t *new_handle_size,
                               uint32_t *retry_timeout_ms)
{
    if (!ctx)
        return -EINVAL;
    struct gatekeeper_client gatekeeper = {
        .send = keymaster_send,
        .context = ctx,
    };
    return gatekeeper_client_enroll(&gatekeeper, user_id,
                                    current_handle, current_handle_size,
                                    current_password, current_password_size,
                                    desired_password, desired_password_size,
                                    new_handle, new_handle_size,
                                    retry_timeout_ms);
}

int fpc_qsee_gatekeeper_verify(struct fpc_qsee *ctx, uint32_t user_id,
                               uint64_t challenge,
                               const void *enrolled_handle,
                               size_t enrolled_handle_size,
                               const void *password, size_t password_size,
                               struct gatekeeper_hw_auth_token *token,
                               uint32_t *retry_timeout_ms)
{
    if (!ctx)
        return -EINVAL;
    struct gatekeeper_client gatekeeper = {
        .send = keymaster_send,
        .context = ctx,
    };
    return gatekeeper_client_verify(&gatekeeper, user_id, challenge,
                                    enrolled_handle, enrolled_handle_size,
                                    password, password_size, token,
                                    retry_timeout_ms);
}

int fpc_qsee_invoke(struct fpc_qsee *ctx, uint32_t route, uint32_t command,
                    const void *request, size_t request_len,
                    void *response, size_t response_len,
                    int32_t *ta_status)
{
    if (!ctx || (request_len && !request) ||
        (response_len && !response) ||
        request_len > FPC_QSEE_MAX_PAYLOAD ||
        response_len > FPC_QSEE_MAX_PAYLOAD)
        return -EINVAL;
    if (ta_status)
        *ta_status = 0;

    memset(ctx->bulk.data, 0, ctx->bulk.size);
    put32(ctx->bulk.data, 0, route);
    put32(ctx->bulk.data, 4, command);
    if (request_len)
        memcpy((char *)ctx->bulk.data + FPC_QSEE_PAYLOAD_OFFSET,
               request, request_len);

    memset(ctx->message.data, 0, ctx->message.size);
    put32(ctx->message.data, 0, FPC_QSEE_BULK_SIZE);

    struct {
        struct tee_ioctl_invoke_arg arg;
        struct tee_ioctl_param param[4];
    } invoke_req = { 0 };
    invoke_req.arg.session = ctx->session;
    invoke_req.arg.num_params = 4;
    invoke_req.param[0] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_INPUT,
        .b = FPC_QSEE_MESSAGE_SIZE,
        .c = (uint32_t)ctx->message.id,
    };
    invoke_req.param[1] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_OUTPUT,
        .a = FPC_QSEE_MESSAGE_SIZE,
        .b = FPC_QSEE_MESSAGE_SIZE,
        .c = (uint32_t)ctx->message.id,
    };
    invoke_req.param[2] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_VALUE_INPUT,
        .a = 4,
        .b = 4,
    };
    invoke_req.param[3] = (struct tee_ioctl_param){
        .attr = TEE_IOCTL_PARAM_ATTR_TYPE_MEMREF_INOUT,
        .b = FPC_QSEE_BULK_SIZE,
        .c = (uint32_t)ctx->bulk.id,
    };
    struct tee_ioctl_buf_data buf = {
        .buf_ptr = (uintptr_t)&invoke_req,
        .buf_len = sizeof(invoke_req),
    };
    if (ioctl(ctx->fd, TEE_IOC_INVOKE, &buf) < 0)
        return -errno;
    if (invoke_req.arg.ret)
        return -EIO;

    int32_t status = (int32_t)get32(ctx->message.data, FPC_QSEE_MESSAGE_SIZE);
    if (status < 0)
        fprintf(stderr, "FPC TA error: route=%u command=%u status=0x%08x\n",
                route, command, (uint32_t)status);
    if (ta_status)
        *ta_status = status;
    if (response_len)
        memcpy(response,
               (const char *)ctx->bulk.data + FPC_QSEE_PAYLOAD_OFFSET,
               response_len);
    return 0;
}

int fpc_qsee_sensor_init(struct fpc_qsee *ctx, int32_t *ta_status)
{
    return fpc_qsee_invoke(ctx, FPC_ROUTE_SENSOR, FPC_SENSOR_INIT,
                           NULL, 0, NULL, 0, ta_status);
}

int fpc_qsee_sensor_command(struct fpc_qsee *ctx, uint32_t command,
                            int32_t *ta_status)
{
    return fpc_qsee_invoke(ctx, FPC_ROUTE_SENSOR, command,
                           NULL, 0, NULL, 0, ta_status);
}

int fpc_qsee_sensor_wakeup_setup(struct fpc_qsee *ctx, int finger_lost,
                                 int32_t *ta_status)
{
    return fpc_qsee_sensor_command(ctx, finger_lost ?
                                   FPC_SENSOR_FINGER_LOST_WAKEUP_SETUP :
                                   FPC_SENSOR_WAKEUP_SETUP, ta_status);
}

int fpc_qsee_sensor_check_finger_lost(struct fpc_qsee *ctx,
                                      int32_t *ta_status)
{
    return fpc_qsee_sensor_command(ctx, FPC_SENSOR_CHECK_FINGER_LOST,
                                   ta_status);
}

int fpc_qsee_sensor_otp_info(struct fpc_qsee *ctx, uint16_t *hardware_id,
                             int32_t *ta_status)
{
    if (!hardware_id)
        return -EINVAL;
    uint8_t response[2] = { 0 };
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_SENSOR, FPC_SENSOR_OTP_INFO,
                              NULL, 0, response, sizeof(response),
                              ta_status);
    if (!ret) {
        uint16_t value;
        memcpy(&value, response, sizeof(value));
        *hardware_id = le16toh(value);
    }
    return ret;
}

int fpc_qsee_sensor_capture(struct fpc_qsee *ctx, uint8_t wait_for_finger,
                            uint32_t factory_mode, uint32_t factory_arg,
                            uint32_t *capture_detail, int32_t *ta_status)
{
    if (!ctx)
        return -EINVAL;
    uint8_t request[16] = { 0 };
    uint8_t response[12] = { 0 };
    request[0] = wait_for_finger ? 1U : 0U;
    put32(request, 4, factory_mode);
    put32(request, 12, factory_arg);
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_SENSOR, FPC_SENSOR_CAPTURE,
                              request, sizeof(request), response,
                              sizeof(response), ta_status);
    if (!ret && capture_detail)
        *capture_detail = get32(response, 8);
    return ret;
}

int fpc_qsee_sensor_deep_sleep(struct fpc_qsee *ctx, int32_t *ta_status)
{
    return fpc_qsee_invoke(ctx, FPC_ROUTE_SENSOR, FPC_SENSOR_DEEP_SLEEP,
                           NULL, 0, NULL, 0, ta_status);
}

void fpc_qsee_cancel(struct fpc_qsee *ctx)
{
    if (ctx)
        atomic_store_explicit(&ctx->cancelled, true, memory_order_relaxed);
}

void fpc_qsee_clear_cancel(struct fpc_qsee *ctx)
{
    if (ctx)
        atomic_store_explicit(&ctx->cancelled, false, memory_order_relaxed);
}

static int read_irq_count_fd(int fd, uint64_t *count)
{
    char buf[32];
    if (lseek(fd, 0, SEEK_SET) < 0)
        return -errno;
    ssize_t size = read(fd, buf, sizeof(buf) - 1);
    if (size < 0)
        return -errno;
    if (size == 0)
        return -EIO;
    buf[size] = '\0';
    size_t i = 0;
    while (i < (size_t)size &&
           (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\n'))
        i++;
    if (i == (size_t)size || buf[i] < '0' || buf[i] > '9')
        return -EIO;
    uint64_t value = 0;
    while (i < (size_t)size && buf[i] >= '0' && buf[i] <= '9') {
        unsigned digit = (unsigned)(buf[i] - '0');
        if (value > (UINT64_MAX - digit) / 10U)
            return -EOVERFLOW;
        value = value * 10U + digit;
        i++;
    }
    while (i < (size_t)size &&
           (buf[i] == ' ' || buf[i] == '\t' ||
            buf[i] == '\n' || buf[i] == '\r'))
        i++;
    if (i != (size_t)size)
        return -EIO;
    *count = value;
    return 0;
}

static int irq_count_path(const char *sysfs_node, char *path, size_t path_size)
{
    if (!sysfs_node || !sysfs_node[0] || !path || !path_size)
        return -EINVAL;
    int length = snprintf(path, path_size, "%s/irq_count", sysfs_node);
    if (length < 0)
        return -EIO;
    if ((size_t)length >= path_size)
        return -ENAMETOOLONG;
    return 0;
}

int fpc_qsee_sysfs_read_irq_count(const char *sysfs_node, uint64_t *count)
{
    if (!count)
        return -EINVAL;
    char path[PATH_MAX];
    int ret = irq_count_path(sysfs_node, path, sizeof(path));
    if (ret)
        return ret;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -errno;
    ret = read_irq_count_fd(fd, count);
    int saved = errno;
    close(fd);
    (void)saved;
    return ret;
}

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000U +
           (uint64_t)ts.tv_nsec / 1000000U;
}

int fpc_qsee_sysfs_wait_irq(struct fpc_qsee *ctx, const char *sysfs_node,
                            uint64_t *count, int timeout_ms)
{
    if (!ctx || !count)
        return -EINVAL;
    if (atomic_load_explicit(&ctx->cancelled, memory_order_relaxed))
        return -ECANCELED;
    char path[PATH_MAX];
    int ret = irq_count_path(sysfs_node, path, sizeof(path));
    if (ret)
        return ret;
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return -errno;

    uint64_t baseline = *count;
    uint64_t current = 0;
    ret = read_irq_count_fd(fd, &current);
    if (ret)
        goto out;
    if (current != baseline) {
        *count = current;
        ret = 0;
        goto out;
    }

    uint64_t deadline = 0;
    if (timeout_ms >= 0)
        deadline = monotonic_ms() + (uint64_t)timeout_ms;
    for (;;) {
        if (atomic_load_explicit(&ctx->cancelled, memory_order_relaxed)) {
            ret = -ECANCELED;
            break;
        }
        int slice = 100;
        if (timeout_ms >= 0) {
            uint64_t now = monotonic_ms();
            if (now >= deadline) {
                ret = -ETIMEDOUT;
                break;
            }
            uint64_t remaining = deadline - now;
            if (remaining < (uint64_t)slice)
                slice = (int)remaining;
        }
        struct pollfd pfd = {
            .fd = fd,
            .events = POLLPRI | POLLERR,
        };
        int poll_ret = poll(&pfd, 1, slice);
        if (poll_ret < 0) {
            if (errno == EINTR)
                continue;
            ret = -errno;
            break;
        }
        if (poll_ret == 0)
            continue;
        ret = read_irq_count_fd(fd, &current);
        if (ret)
            break;
        if (current != baseline) {
            *count = current;
            ret = 0;
            break;
        }
    }

out:
    close(fd);
    return ret;
}

static int sensor_timeout_remaining(int timeout_ms, uint64_t deadline)
{
    if (timeout_ms < 0)
        return -1;
    uint64_t now = monotonic_ms();
    if (now >= deadline)
        return 0;
    uint64_t remaining = deadline - now;
    return remaining > (uint64_t)INT_MAX ? INT_MAX : (int)remaining;
}

static int sensor_send_status(struct fpc_qsee *ctx, uint32_t operation,
                              int32_t *ta_status)
{
    int ret = fpc_qsee_sensor_command(ctx, operation, ta_status);
    if (ret)
        return ret;
    if (*ta_status < 0)
        return *ta_status;
    return 0;
}

int fpc_qsee_sensor_wait_finger_lost(struct fpc_qsee *ctx,
                                     const char *sysfs_node, int timeout_ms)
{
    if (!ctx || !sysfs_node || !sysfs_node[0])
        return -EINVAL;
    uint64_t count = 0;
    int ret = fpc_qsee_sysfs_read_irq_count(sysfs_node, &count);
    if (ret)
        return ret;
    uint64_t deadline = timeout_ms >= 0 ?
        monotonic_ms() + (uint64_t)timeout_ms : 0;

    for (;;) {
        int32_t status = 0;
        if (atomic_load_explicit(&ctx->cancelled, memory_order_relaxed))
            return -ECANCELED;
        ret = sensor_send_status(ctx, FPC_SENSOR_FINGER_LOST_WAKEUP_SETUP,
                                 &status);
        if (ret)
            return ret;
        ret = fpc_qsee_sensor_check_finger_lost(ctx, &status);
        if (ret)
            return ret;
        if (status < 0)
            return status;
        /* fpcenu reports a positive status when the finger is truly gone;
         * zero means a finger is still present on the sensor. */
        if (status > 0)
            return 0;
        int timeout = sensor_timeout_remaining(timeout_ms, deadline);
        if (timeout == 0 && timeout_ms >= 0)
            return -ETIMEDOUT;
        ret = fpc_qsee_sysfs_wait_irq(ctx, sysfs_node, &count, timeout);
        if (ret)
            return ret;
    }
}

int fpc_qsee_sensor_wait_finger_lost_wet(struct fpc_qsee *ctx,
                                         const char *sysfs_node,
                                         int timeout_ms)
{
    /* fpcenu has no separate IRQ qualification or zone-count command; the
     * finger-lost check itself is the wet/dry qualification result. */
    return fpc_qsee_sensor_wait_finger_lost(ctx, sysfs_node, timeout_ms);
}

int fpc_qsee_sensor_wait_finger_down(struct fpc_qsee *ctx,
                                     const char *sysfs_node, int timeout_ms)
{
    if (!ctx || !sysfs_node || !sysfs_node[0])
        return -EINVAL;
    uint64_t count = 0;
    int ret = fpc_qsee_sysfs_read_irq_count(sysfs_node, &count);
    if (ret)
        return ret;
    int32_t status = 0;
    ret = sensor_send_status(ctx, FPC_SENSOR_WAKEUP_SETUP, &status);
    if (ret)
        return ret;
    return fpc_qsee_sysfs_wait_irq(ctx, sysfs_node, &count, timeout_ms);
}

int fpc_qsee_sensor_capture_sequence(struct fpc_qsee *ctx,
                                     const char *sysfs_node,
                                     int wait_for_finger, int timeout_ms,
                                     uint32_t *capture_detail)
{
    if (!ctx || !capture_detail ||
        (wait_for_finger && (!sysfs_node || !sysfs_node[0])))
        return -EINVAL;
    if (atomic_load_explicit(&ctx->cancelled, memory_order_relaxed))
        return -ECANCELED;
    *capture_detail = 0;
    int32_t status = 0;
    int ret;

    if (!wait_for_finger) {
        ret = fpc_qsee_sensor_capture(ctx, 0, 0, 0, capture_detail,
                                      &status);
        int32_t sleep_status = 0;
        (void)fpc_qsee_sensor_deep_sleep(ctx, &sleep_status);
        if (ret)
            return ret;
        return status;
    }

    uint64_t deadline = timeout_ms >= 0 ?
        monotonic_ms() + (uint64_t)timeout_ms : 0;
    int initial_timeout = sensor_timeout_remaining(timeout_ms, deadline);
    ret = fpc_qsee_sensor_wait_finger_lost_wet(ctx, sysfs_node,
                                               initial_timeout);
    if (ret)
        goto restore;

    status = 1;
    for (;;) {
        if (atomic_load_explicit(&ctx->cancelled, memory_order_relaxed)) {
            ret = -ECANCELED;
            break;
        }
        int timeout = sensor_timeout_remaining(timeout_ms, deadline);
        if (timeout == 0 && timeout_ms >= 0) {
            ret = -ETIMEDOUT;
            break;
        }
        ret = fpc_qsee_sensor_wait_finger_down(ctx, sysfs_node, timeout);
        if (ret)
            break;
        ret = fpc_qsee_sensor_capture(ctx, 1, 0, 0, capture_detail,
                                      &status);
        if (ret)
            break;
        /* Status 1 means the finger-down flag was not set yet; re-arm and
         * wait for the next IRQ edge.  Zero is a captured image; other
         * positive statuses are image-quality results for the caller. */
        if (status != 1)
            break;
        /* Re-arming can itself produce an IRQ with no finger present.
         * Status 1 is still waiting, not an image-quality retry. Keep it
         * inside the acquisition loop and avoid a tight SCM/IRQ spin. */
        const struct timespec backoff = { .tv_nsec = 20000000 };
        (void)nanosleep(&backoff, NULL);
    }

restore: {
        int32_t sleep_status = 0;
        (void)fpc_qsee_sensor_deep_sleep(ctx, &sleep_status);
    }
    if (ret)
        return ret;
    return status;
}

int fpc_qsee_bio_init(struct fpc_qsee *ctx, int32_t *ta_status)
{
    return fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC, FPC_BIO_INIT,
                           NULL, 0, NULL, 0, ta_status);
}

int fpc_qsee_bio_begin_enroll(struct fpc_qsee *ctx, int32_t *ta_status)
{
    return fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC, FPC_BIO_BEGIN_ENROLL,
                           NULL, 0, NULL, 0, ta_status);
}

int fpc_qsee_bio_enroll(struct fpc_qsee *ctx, uint32_t *remaining,
                        int32_t *ta_status)
{
    if (!ctx || !remaining)
        return -EINVAL;
    uint8_t response[4] = { 0 };
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC, FPC_BIO_ENROLL,
                              NULL, 0, response, sizeof(response),
                              ta_status);
    if (!ret)
        *remaining = get32(response, 0);
    return ret;
}

int fpc_qsee_bio_end_enroll(struct fpc_qsee *ctx, uint32_t *finger_id,
                            int32_t *ta_status)
{
    if (!ctx || !finger_id)
        return -EINVAL;
    uint8_t response[4] = { 0 };
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC, FPC_BIO_END_ENROLL,
                              NULL, 0, response, sizeof(response),
                              ta_status);
    if (!ret)
        *finger_id = get32(response, 0);
    return ret;
}

int fpc_qsee_bio_identify(struct fpc_qsee *ctx, uint32_t *finger_id,
                          struct fpc_identify_stats *stats,
                          int32_t *ta_status)
{
    if (!ctx || !finger_id)
        return -EINVAL;
    uint8_t response[28] = { 0 };
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC, FPC_BIO_IDENTIFY,
                              NULL, 0, response, sizeof(response),
                              ta_status);
    if (!ret) {
        *finger_id = get32(response, 0);
        if (stats) {
            stats->coverage = get32(response, 4);
            stats->quality = get32(response, 8);
            stats->covered_zones = get32(response, 12);
            stats->is_finger = get32(response, 16);
            stats->template_utilization = get32(response, 20);
            stats->template_index = get32(response, 24);
        }
    }
    return ret;
}

int fpc_qsee_bio_update_template(struct fpc_qsee *ctx, int *changed,
                                 int32_t *ta_status)
{
    if (!ctx || !changed)
        return -EINVAL;
    uint8_t response[4] = { 0 };
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC,
                              FPC_BIO_UPDATE_TEMPLATE,
                              NULL, 0, response, sizeof(response),
                              ta_status);
    if (!ret)
        *changed = get32(response, 0) != 0;
    return ret;
}

int fpc_qsee_bio_load_empty_db(struct fpc_qsee *ctx, int32_t *ta_status)
{
    return fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC, FPC_BIO_LOAD_EMPTY_DB,
                           NULL, 0, NULL, 0, ta_status);
}

int fpc_qsee_bio_enumerate_ids(struct fpc_qsee *ctx, uint32_t *ids,
                               size_t *count, int32_t *ta_status)
{
    if (!ctx || !count || *count > FPC_QSEE_MAX_TEMPLATES ||
        (*count && !ids))
        return -EINVAL;
    size_t capacity = *count;
    uint8_t request[4] = { 0 };
    put32(request, 0, (uint32_t)capacity);
    uint8_t response[4 + FPC_QSEE_MAX_TEMPLATES * 4U] = { 0 };
    size_t response_len = 4U + capacity * 4U;
    int32_t status = 0;
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC,
                              FPC_BIO_ENUMERATE_IDS,
                              request, sizeof(request), response,
                              response_len, &status);
    if (ta_status)
        *ta_status = status;
    if (!ret && status >= 0) {
        uint32_t returned = get32(response, 0);
        if (returned > capacity) {
            *count = 0;
            return -ENOSPC;
        }
        for (uint32_t i = 0; i < returned; i++) {
            uint32_t id;
            memcpy(&id, response + 4U + (size_t)i * 4U, sizeof(id));
            ids[i] = le32toh(id);
        }
        *count = returned;
    } else if (!ret) {
        *count = 0;
    }
    return ret;
}

int fpc_qsee_bio_delete(struct fpc_qsee *ctx, uint32_t finger_id,
                        int32_t *ta_status)
{
    if (!ctx || !finger_id)
        return -EINVAL;
    uint8_t request[4] = { 0 };
    put32(request, 0, finger_id);
    return fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC, FPC_BIO_DELETE,
                           request, sizeof(request), NULL, 0, ta_status);
}

int fpc_qsee_bio_store_indices(struct fpc_qsee *ctx, int32_t *ta_status)
{
    return fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC, FPC_BIO_STORE_INDICES,
                           NULL, 0, NULL, 0, ta_status);
}

int fpc_qsee_bio_get_database_id(struct fpc_qsee *ctx, uint64_t *database_id,
                                 int32_t *ta_status)
{
    if (!ctx || !database_id)
        return -EINVAL;
    uint8_t response[16] = { 0 };
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC,
                              FPC_BIO_GET_DATABASE_ID,
                              NULL, 0, response, sizeof(response),
                              ta_status);
    if (!ret)
        *database_id = get64(response, 8);
    return ret;
}

int fpc_qsee_bio_load_instance_data(struct fpc_qsee *ctx,
                                    int32_t *ta_status)
{
    return fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC,
                           FPC_BIO_LOAD_INSTANCE_DATA,
                           NULL, 0, NULL, 0, ta_status);
}

int fpc_qsee_bio_set_gid(struct fpc_qsee *ctx, uint32_t gid,
                         int32_t *ta_status)
{
    if (!ctx)
        return -EINVAL;
    uint8_t request[4] = { 0 };
    put32(request, 0, gid);
    return fpc_qsee_invoke(ctx, FPC_ROUTE_BIOMETRIC, FPC_BIO_SET_GID,
                           request, sizeof(request), NULL, 0, ta_status);
}

int fpc_qsee_db_get_size(struct fpc_qsee *ctx, uint32_t *wrapped_size,
                         int32_t *ta_status)
{
    if (!ctx || !wrapped_size)
        return -EINVAL;
    uint8_t response[4] = { 0 };
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_DB, FPC_DB_GET_SIZE,
                              NULL, 0, response, sizeof(response),
                              ta_status);
    if (!ret)
        *wrapped_size = get32(response, 0);
    return ret;
}

int fpc_qsee_db_open(struct fpc_qsee *ctx, uint32_t mode, uint32_t size,
                     int32_t *ta_status)
{
    if (!ctx || mode > 1U)
        return -EINVAL;
    uint8_t request[12] = { 0 };
    put32(request, 4, mode);
    put32(request, 8, size);
    return fpc_qsee_invoke(ctx, FPC_ROUTE_DB, FPC_DB_OPEN,
                           request, sizeof(request), NULL, 0, ta_status);
}

int fpc_qsee_db_close(struct fpc_qsee *ctx, int32_t *ta_status)
{
    return fpc_qsee_invoke(ctx, FPC_ROUTE_DB, FPC_DB_CLOSE,
                           NULL, 0, NULL, 0, ta_status);
}

int fpc_qsee_db_read(struct fpc_qsee *ctx, void *data, uint32_t count,
                     uint32_t *remaining, int32_t *ta_status)
{
    if (!ctx || !data || !count || count > FPC_QSEE_DB_MAX_CHUNK)
        return -EINVAL;
    uint8_t request[4] = { 0 };
    put32(request, 0, count);
    uint8_t response[4 + FPC_QSEE_DB_MAX_CHUNK] = { 0 };
    int32_t status = 0;
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_DB, FPC_DB_READ,
                              request, sizeof(request), response,
                              4U + count, &status);
    if (ta_status)
        *ta_status = status;
    if (!ret && status >= 0) {
        memcpy(data, response + 4, count);
        if (remaining)
            *remaining = (uint32_t)status;
    } else if (!ret && remaining) {
        *remaining = 0;
    }
    return ret;
}

int fpc_qsee_db_write(struct fpc_qsee *ctx, const void *data, uint32_t count,
                      uint32_t *remaining, int32_t *ta_status)
{
    if (!ctx || !data || !count || count > FPC_QSEE_DB_MAX_CHUNK)
        return -EINVAL;
    uint8_t request[4 + FPC_QSEE_DB_MAX_CHUNK] = { 0 };
    put32(request, 0, count);
    memcpy(request + 4, data, count);
    int32_t status = 0;
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_DB, FPC_DB_WRITE,
                              request, 4U + count, NULL, 0, &status);
    if (ta_status)
        *ta_status = status;
    if (!ret && status >= 0 && remaining)
        *remaining = (uint32_t)status;
    else if (!ret && remaining)
        *remaining = 0;
    return ret;
}

int fpc_qsee_db_load_blob(struct fpc_qsee *ctx, const void *blob,
                          size_t blob_size, int32_t *ta_status)
{
    if (!ctx || !blob || !blob_size || blob_size > UINT32_MAX ||
        blob_size > FPC_QSEE_DB_MAX_SIZE)
        return -EINVAL;
    int32_t status = 0;
    int result = 0;
    int opened = 0;
    int ret = fpc_qsee_db_open(ctx, 1, (uint32_t)blob_size, &status);
    if (ret) {
        result = ret;
        goto out;
    }
    if (status < 0) {
        result = status;
        goto out;
    }
    if (status != 0) {
        result = -EPROTO;
        goto out;
    }
    opened = 1;

    const uint8_t *input = blob;
    size_t offset = 0;
    while (offset < blob_size) {
        size_t left = blob_size - offset;
        uint32_t chunk = left > FPC_QSEE_DB_MAX_CHUNK ?
            FPC_QSEE_DB_MAX_CHUNK : (uint32_t)left;
        uint32_t remaining = 0;
        ret = fpc_qsee_db_write(ctx, input + offset, chunk, &remaining,
                                &status);
        if (ret) {
            result = ret;
            break;
        }
        if (status < 0) {
            result = status;
            break;
        }
        if ((size_t)status != left - chunk ||
            (remaining && remaining != (uint32_t)status)) {
            result = -EPROTO;
            break;
        }
        offset += chunk;
    }

    if (opened) {
        int32_t close_status = 0;
        int close_ret = fpc_qsee_db_close(ctx, &close_status);
        if (!result) {
            if (close_ret)
                result = close_ret;
            else if (close_status < 0) {
                status = close_status;
                result = close_status;
            } else {
                status = close_status;
            }
        } else if (close_ret) {
            /* Keep the first transfer error. */
        } else if (close_status < 0) {
            status = close_status;
        }
    }

out:
    if (ta_status)
        *ta_status = status;
    return result;
}

int fpc_qsee_db_store_blob(struct fpc_qsee *ctx, void **blob,
                           size_t *blob_size, int32_t *ta_status)
{
    if (!ctx || !blob || !blob_size)
        return -EINVAL;
    *blob = NULL;
    *blob_size = 0;
    int32_t status = 0;
    int result = 0;
    int opened = 0;
    uint32_t wrapped_size = 0;
    uint8_t *output = NULL;

    int ret = fpc_qsee_db_get_size(ctx, &wrapped_size, &status);
    if (ret) {
        result = ret;
        goto out;
    }
    if (status < 0) {
        result = status;
        goto out;
    }
    if (!wrapped_size || wrapped_size > FPC_QSEE_DB_MAX_SIZE) {
        result = -EFBIG;
        goto out;
    }
    output = malloc(wrapped_size);
    if (!output) {
        result = -ENOMEM;
        goto out;
    }
    ret = fpc_qsee_db_open(ctx, 0, wrapped_size, &status);
    if (ret) {
        result = ret;
        goto out;
    }
    if (status < 0) {
        result = status;
        goto out;
    }
    if (status != 0) {
        result = -EPROTO;
        goto out;
    }
    opened = 1;

    uint32_t remaining = wrapped_size;
    uint32_t offset = 0;
    while (remaining) {
        uint32_t chunk = remaining > FPC_QSEE_DB_MAX_CHUNK ?
            FPC_QSEE_DB_MAX_CHUNK : remaining;
        uint32_t after = 0;
        ret = fpc_qsee_db_read(ctx, output + offset, chunk, &after,
                               &status);
        if (ret) {
            result = ret;
            break;
        }
        if (status < 0) {
            result = status;
            break;
        }
        if (after != remaining - chunk || (uint32_t)status != after) {
            result = -EPROTO;
            break;
        }
        offset += chunk;
        remaining = after;
    }

    if (opened) {
        int32_t close_status = 0;
        int close_ret = fpc_qsee_db_close(ctx, &close_status);
        if (!result) {
            if (close_ret)
                result = close_ret;
            else if (close_status < 0) {
                status = close_status;
                result = close_status;
            } else {
                status = close_status;
            }
        } else if (!close_ret && close_status < 0) {
            status = close_status;
        }
    }
    if (!result) {
        *blob = output;
        *blob_size = wrapped_size;
        output = NULL;
    }

out:
    if (output) {
        secure_clear(output, wrapped_size);
        free(output);
    }
    if (ta_status)
        *ta_status = status;
    return result;
}

int fpc_qsee_hw_auth_unwrap_token_key(struct fpc_qsee *ctx,
                                      const void *blob, size_t blob_len,
                                      int32_t *ta_status)
{
    if (!ctx || !blob || !blob_len || blob_len > UINT32_MAX ||
        blob_len > FPC_QSEE_MAX_PAYLOAD - 4)
        return -EINVAL;
    size_t payload_len = 4 + blob_len;
    uint8_t *payload = malloc(payload_len);
    if (!payload)
        return -ENOMEM;
    uint32_t length_le = htole32((uint32_t)blob_len);
    memcpy(payload, &length_le, sizeof(length_le));
    memcpy(payload + 4, blob, blob_len);
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_HW_AUTH,
                              FPC_AUTH_UNWRAP_TOKEN_KEY,
                              payload, payload_len, NULL, 0, ta_status);
    memset(payload, 0, payload_len);
    free(payload);
    return ret;
}

int fpc_qsee_hw_auth_initialize(struct fpc_qsee *ctx, int32_t *ta_status)
{
    if (!ctx)
        return -EINVAL;
    if (ta_status)
        *ta_status = 0;
    void *blob = NULL;
    size_t blob_size = 0;
    int ret = fpc_qsee_keymaster_get_auth_token_key(ctx, &blob, &blob_size);
    if (!ret)
        ret = fpc_qsee_hw_auth_unwrap_token_key(ctx, blob, blob_size,
                                                ta_status);
    if (blob) {
        secure_clear(blob, blob_size);
        free(blob);
    }
    return ret;
}

int fpc_qsee_hw_auth_get_enrollment_challenge(struct fpc_qsee *ctx,
                                              uint64_t *challenge,
                                              int32_t *ta_status)
{
    if (!ctx || !challenge)
        return -EINVAL;
    uint8_t response[8] = { 0 };
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_HW_AUTH,
                              FPC_AUTH_GET_ENROLL_CHALLENGE,
                              NULL, 0, response, sizeof(response),
                              ta_status);
    if (!ret)
        *challenge = get64(response, 0);
    return ret;
}

int fpc_qsee_hw_auth_authorize_enrollment(struct fpc_qsee *ctx,
                                          const void *hat, size_t hat_len,
                                          int32_t *ta_status)
{
    if (!ctx || !hat || hat_len != FPC_QSEE_MAX_HAT_SIZE)
        return -EINVAL;
    uint8_t payload[4 + FPC_QSEE_MAX_HAT_SIZE] = { 0 };
    put32(payload, 0, (uint32_t)hat_len);
    memcpy(payload + 4, hat, hat_len);
    return fpc_qsee_invoke(ctx, FPC_ROUTE_HW_AUTH,
                           FPC_AUTH_AUTHORIZE_ENROLL,
                           payload, sizeof(payload), NULL, 0, ta_status);
}

int fpc_qsee_hw_auth_set_challenge(struct fpc_qsee *ctx, uint64_t challenge,
                                   int32_t *ta_status)
{
    if (!ctx)
        return -EINVAL;
    uint8_t request[8] = { 0 };
    put64(request, 0, challenge);
    return fpc_qsee_invoke(ctx, FPC_ROUTE_HW_AUTH,
                           FPC_AUTH_SET_CHALLENGE,
                           request, sizeof(request), NULL, 0, ta_status);
}

int fpc_qsee_hw_auth_get_result(struct fpc_qsee *ctx, void *hat,
                                size_t hat_len, int32_t *ta_status)
{
    if (!ctx || !hat || hat_len != FPC_QSEE_MAX_HAT_SIZE)
        return -EINVAL;
    uint8_t request[4] = { 0 };
    put32(request, 0, (uint32_t)hat_len);
    uint8_t response[4 + FPC_QSEE_MAX_HAT_SIZE] = { 0 };
    int ret = fpc_qsee_invoke(ctx, FPC_ROUTE_HW_AUTH,
                              FPC_AUTH_GET_AUTH_RESULT,
                              request, sizeof(request), response,
                              sizeof(response), ta_status);
    if (!ret)
        memcpy(hat, response + 4, hat_len);
    return ret;
}

int fpc_qsee_hw_auth_set_token_validation(struct fpc_qsee *ctx, int enabled,
                                          int32_t *ta_status)
{
    if (!ctx)
        return -EINVAL;
    uint8_t request[1] = { enabled ? 1U : 0U };
    return fpc_qsee_invoke(ctx, FPC_ROUTE_HW_AUTH,
                           FPC_AUTH_TOKEN_VALIDATION,
                           request, sizeof(request), NULL, 0, ta_status);
}
