/* SPDX-License-Identifier: MIT */
/* Minimal client for the elish fpcenu TA over the generic QSEECOM TEE ABI. */
#pragma once

#include <stddef.h>
#include <stdint.h>

#define FPC_QSEE_BULK_SIZE 4096U
#define FPC_QSEE_MESSAGE_SIZE 64U
#define FPC_QSEE_PAYLOAD_OFFSET 8U
#define FPC_QSEE_MAX_PAYLOAD (FPC_QSEE_BULK_SIZE - FPC_QSEE_PAYLOAD_OFFSET)
#define FPC_QSEE_MAX_HAT_SIZE 69U
#define FPC_QSEE_DB_MAX_CHUNK (FPC_QSEE_MAX_PAYLOAD - 4U)
#define FPC_QSEE_DB_MAX_SIZE (16U * 1024U * 1024U)
#define FPC_QSEE_MAX_TEMPLATES 5U

enum fpc_route {
    FPC_ROUTE_SENSOR = 10,
    FPC_ROUTE_BIOMETRIC = 11,
    FPC_ROUTE_HW_AUTH = 3,
    FPC_ROUTE_DB = 4,
};

enum fpc_sensor_op {
    FPC_SENSOR_INIT = 0,
    FPC_SENSOR_CHECK_FINGER_LOST = 1,
    FPC_SENSOR_FINGER_LOST_WAKEUP_SETUP = 2,
    FPC_SENSOR_WAKEUP_SETUP = 3,
    FPC_SENSOR_CAPTURE = 4,
    FPC_SENSOR_DEEP_SLEEP = 5,
    FPC_SENSOR_OTP_INFO = 6,
};

enum fpc_bio_op {
    FPC_BIO_INIT = 0,
    FPC_BIO_BEGIN_ENROLL = 1,
    FPC_BIO_ENROLL = 2,
    FPC_BIO_END_ENROLL = 3,
    FPC_BIO_IDENTIFY = 4,
    FPC_BIO_UPDATE_TEMPLATE = 5,
    FPC_BIO_LOAD_EMPTY_DB = 7,
    FPC_BIO_ENUMERATE_IDS = 8,
    FPC_BIO_DELETE = 9,
    FPC_BIO_STORE_INDICES = 10,
    FPC_BIO_GET_DATABASE_ID = 11,
    FPC_BIO_LOAD_INSTANCE_DATA = 19,
    FPC_BIO_SET_GID = 20,
};

enum fpc_db_op {
    FPC_DB_GET_SIZE = 6,
    FPC_DB_OPEN = 14,
    FPC_DB_CLOSE = 15,
    FPC_DB_READ = 16,
    FPC_DB_WRITE = 17,
};

enum fpc_hw_auth_op {
    FPC_AUTH_SET_CHALLENGE = 1,
    FPC_AUTH_GET_ENROLL_CHALLENGE = 2,
    FPC_AUTH_AUTHORIZE_ENROLL = 3,
    FPC_AUTH_GET_AUTH_RESULT = 4,
    FPC_AUTH_UNWRAP_TOKEN_KEY = 5,
    FPC_AUTH_TOKEN_VALIDATION = 6,
};

/* Output layout of fpcenu bio command 4 (identify).  These fields come from
 * bulk+12..bulk+32 (payload offsets 4..24); they are not the FPC1553 layout. */
struct fpc_identify_stats {
    uint32_t coverage;
    uint32_t quality;
    uint32_t covered_zones;
    uint32_t is_finger;
    uint32_t template_utilization;
    uint32_t template_index;
};

struct fpc_qsee;
struct gatekeeper_hw_auth_token;

/* Open a TEE session on ta_name through the QSEECOM implementation. */
int fpc_qsee_open(const char *device, const char *ta_name,
                  struct fpc_qsee **out);
/* Close the session and release all shared memory. Returns 0 or -errno. */
int fpc_qsee_close(struct fpc_qsee *ctx);

/* Send one fpcenu request. request/response cover bulk+8 onwards. The TA
 * status from message+64 is returned in *ta_status (when non-NULL), while
 * the return value is only the transport/TEE result. */
int fpc_qsee_invoke(struct fpc_qsee *ctx, uint32_t route, uint32_t command,
                    const void *request, size_t request_len,
                    void *response, size_t response_len,
                    int32_t *ta_status);

int fpc_qsee_sensor_init(struct fpc_qsee *ctx, int32_t *ta_status);
int fpc_qsee_sensor_command(struct fpc_qsee *ctx, uint32_t command,
                            int32_t *ta_status);
int fpc_qsee_sensor_wakeup_setup(struct fpc_qsee *ctx, int finger_lost,
                                 int32_t *ta_status);
int fpc_qsee_sensor_check_finger_lost(struct fpc_qsee *ctx,
                                      int32_t *ta_status);
int fpc_qsee_sensor_otp_info(struct fpc_qsee *ctx, uint16_t *hardware_id,
                             int32_t *ta_status);
int fpc_qsee_sensor_capture(struct fpc_qsee *ctx, uint8_t wait_for_finger,
                            uint32_t factory_mode, uint32_t factory_arg,
                            uint32_t *capture_detail, int32_t *ta_status);
int fpc_qsee_sensor_deep_sleep(struct fpc_qsee *ctx, int32_t *ta_status);

/* Higher-level sensor wait/capture helpers.  They combine the fpcenu sensor
 * commands with the kernel driver's irq_count sysfs attribute.  Return 0 on a
 * captured image, a positive sensor status when the caller should retry, or a
 * negative errno / TA status on error.  timeout_ms < 0 waits indefinitely. */
int fpc_qsee_sensor_wait_finger_lost(struct fpc_qsee *ctx,
                                     const char *sysfs_node, int timeout_ms);
int fpc_qsee_sensor_wait_finger_lost_wet(struct fpc_qsee *ctx,
                                         const char *sysfs_node,
                                         int timeout_ms);
int fpc_qsee_sensor_wait_finger_down(struct fpc_qsee *ctx,
                                     const char *sysfs_node, int timeout_ms);
int fpc_qsee_sensor_capture_sequence(struct fpc_qsee *ctx,
                                     const char *sysfs_node,
                                     int wait_for_finger, int timeout_ms,
                                     uint32_t *capture_detail);

/* Request cancellation of a blocking IRQ wait on another thread. */
void fpc_qsee_cancel(struct fpc_qsee *ctx);
void fpc_qsee_clear_cancel(struct fpc_qsee *ctx);
/* Read /sys/bus/platform/devices/.../irq_count. */
int fpc_qsee_sysfs_read_irq_count(const char *sysfs_node, uint64_t *count);
/* Wait until irq_count changes from *count; updates *count on success.
 * timeout_ms < 0 waits indefinitely, 0 only checks for an already pending
 * change.  Returns 0, -ETIMEDOUT, -ECANCELED or another -errno. */
int fpc_qsee_sysfs_wait_irq(struct fpc_qsee *ctx, const char *sysfs_node,
                            uint64_t *count, int timeout_ms);

int fpc_qsee_bio_init(struct fpc_qsee *ctx, int32_t *ta_status);
int fpc_qsee_bio_begin_enroll(struct fpc_qsee *ctx, int32_t *ta_status);
int fpc_qsee_bio_enroll(struct fpc_qsee *ctx, uint32_t *remaining,
                        int32_t *ta_status);
int fpc_qsee_bio_end_enroll(struct fpc_qsee *ctx, uint32_t *finger_id,
                            int32_t *ta_status);
int fpc_qsee_bio_identify(struct fpc_qsee *ctx, uint32_t *finger_id,
                          struct fpc_identify_stats *stats,
                          int32_t *ta_status);
int fpc_qsee_bio_update_template(struct fpc_qsee *ctx, int *changed,
                                 int32_t *ta_status);
int fpc_qsee_bio_load_empty_db(struct fpc_qsee *ctx, int32_t *ta_status);
int fpc_qsee_bio_enumerate_ids(struct fpc_qsee *ctx, uint32_t *ids,
                               size_t *count, int32_t *ta_status);
int fpc_qsee_bio_delete(struct fpc_qsee *ctx, uint32_t finger_id,
                        int32_t *ta_status);
int fpc_qsee_bio_store_indices(struct fpc_qsee *ctx, int32_t *ta_status);
int fpc_qsee_bio_get_database_id(struct fpc_qsee *ctx, uint64_t *database_id,
                                 int32_t *ta_status);
int fpc_qsee_bio_load_instance_data(struct fpc_qsee *ctx,
                                    int32_t *ta_status);
int fpc_qsee_bio_set_gid(struct fpc_qsee *ctx, uint32_t gid,
                         int32_t *ta_status);

int fpc_qsee_db_get_size(struct fpc_qsee *ctx, uint32_t *wrapped_size,
                         int32_t *ta_status);
int fpc_qsee_db_open(struct fpc_qsee *ctx, uint32_t mode, uint32_t size,
                     int32_t *ta_status);
int fpc_qsee_db_close(struct fpc_qsee *ctx, int32_t *ta_status);
int fpc_qsee_db_read(struct fpc_qsee *ctx, void *data, uint32_t count,
                     uint32_t *remaining, int32_t *ta_status);
int fpc_qsee_db_write(struct fpc_qsee *ctx, const void *data, uint32_t count,
                      uint32_t *remaining, int32_t *ta_status);

/* Export/import the complete wrapped database through route 4, splitting it
 * into chunks that fit the 4096-byte bulk buffer.  Return 0 when the whole
 * transfer and TA status succeeded; otherwise return the first transport,
 * protocol or negative TA status and leave *ta_status at the last TA status.
 * fpc_qsee_db_store_blob allocates *blob with malloc; free it after clearing. */
int fpc_qsee_db_load_blob(struct fpc_qsee *ctx, const void *blob,
                          size_t blob_size, int32_t *ta_status);
int fpc_qsee_db_store_blob(struct fpc_qsee *ctx, void **blob,
                           size_t *blob_size, int32_t *ta_status);

/* Keymaster64 session over the same TEE device.  The handshake (GET_VERSION,
 * SET_VERSION) runs automatically before the first request. */
int fpc_qsee_keymaster_open(struct fpc_qsee *ctx);
int fpc_qsee_keymaster_get_auth_token_key(struct fpc_qsee *ctx,
                                          void **blob, size_t *blob_size);
int fpc_qsee_gatekeeper_enroll(struct fpc_qsee *ctx, uint32_t user_id,
                               const void *current_handle,
                               size_t current_handle_size,
                               const void *current_password,
                               size_t current_password_size,
                               const void *desired_password,
                               size_t desired_password_size,
                               void **new_handle, size_t *new_handle_size,
                               uint32_t *retry_timeout_ms);
int fpc_qsee_gatekeeper_verify(struct fpc_qsee *ctx, uint32_t user_id,
                               uint64_t challenge,
                               const void *enrolled_handle,
                               size_t enrolled_handle_size,
                               const void *password, size_t password_size,
                               struct gatekeeper_hw_auth_token *token,
                               uint32_t *retry_timeout_ms);

int fpc_qsee_hw_auth_unwrap_token_key(struct fpc_qsee *ctx,
                                      const void *blob, size_t blob_len,
                                      int32_t *ta_status);
int fpc_qsee_hw_auth_initialize(struct fpc_qsee *ctx, int32_t *ta_status);
int fpc_qsee_hw_auth_get_enrollment_challenge(struct fpc_qsee *ctx,
                                              uint64_t *challenge,
                                              int32_t *ta_status);
int fpc_qsee_hw_auth_authorize_enrollment(struct fpc_qsee *ctx,
                                          const void *hat, size_t hat_len,
                                          int32_t *ta_status);
int fpc_qsee_hw_auth_set_challenge(struct fpc_qsee *ctx, uint64_t challenge,
                                   int32_t *ta_status);
int fpc_qsee_hw_auth_get_result(struct fpc_qsee *ctx, void *hat,
                                size_t hat_len, int32_t *ta_status);
int fpc_qsee_hw_auth_set_token_validation(struct fpc_qsee *ctx, int enabled,
                                          int32_t *ta_status);
