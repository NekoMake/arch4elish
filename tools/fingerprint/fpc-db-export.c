/* SPDX-License-Identifier: MIT */
/* Read-only export of the elish fpcenu database (route 4, mode 0), plus an
 * explicit round-trip check that re-imports the identical wrapped blob.
 * Requires the fpcenu TA to be loaded and /dev/teeN accessible.
 */
#define _GNU_SOURCE
#include "fpc-qsee-client.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static uint64_t fnv1a64(const uint8_t *data, size_t len)
{
    uint64_t hash = UINT64_C(14695981039346656037);
    for (size_t i = 0; i < len; i++) {
        hash ^= data[i];
        hash *= UINT64_C(1099511628211);
    }
    return hash;
}

static int write_file(const char *path, const uint8_t *data, size_t len)
{
    int fd = open(path, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW,
                  0600);
    if (fd < 0) {
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        return -1;
    }
    FILE *file = fdopen(fd, "wb");
    if (!file) {
        close(fd);
        fprintf(stderr, "%s: %s\n", path, strerror(errno));
        return -1;
    }
    size_t written = fwrite(data, 1, len, file);
    int sync_ret = fflush(file);
    if (!sync_ret)
        sync_ret = fsync(fd);
    int close_ret = fclose(file);
    return (written == len && !sync_ret && !close_ret) ? 0 : -1;
}

static int export_blob(struct fpc_qsee *ctx, uint8_t **out, size_t *out_len)
{
    int32_t status = 0;
    int ret = fpc_qsee_db_store_blob(ctx, (void **)out, out_len, &status);
    if (ret) {
        fprintf(stderr, "db store: %s (TA status=%" PRId32 ")\n",
                strerror(-ret), status);
        return -1;
    }
    return 0;
}

struct database_snapshot {
    uint64_t database_id;
    uint32_t ids[FPC_QSEE_MAX_TEMPLATES];
    size_t count;
};

static int compare_id(const void *left, const void *right)
{
    uint32_t a = *(const uint32_t *)left;
    uint32_t b = *(const uint32_t *)right;
    return (a > b) - (a < b);
}

static int snapshot(struct fpc_qsee *ctx, struct database_snapshot *state)
{
    int32_t status = 0;
    memset(state, 0, sizeof(*state));
    int ret = fpc_qsee_bio_get_database_id(ctx, &state->database_id, &status);
    if (ret || status) {
        fprintf(stderr, "database ID: ret=%d status=%" PRId32 "\n", ret, status);
        return -1;
    }
    state->count = FPC_QSEE_MAX_TEMPLATES;
    ret = fpc_qsee_bio_enumerate_ids(ctx, state->ids, &state->count, &status);
    if (ret || status || state->count > FPC_QSEE_MAX_TEMPLATES) {
        fprintf(stderr, "template IDs: ret=%d status=%" PRId32 "\n", ret, status);
        return -1;
    }
    qsort(state->ids, state->count, sizeof(state->ids[0]), compare_id);
    for (size_t i = 0; i < state->count; i++) {
        if (!state->ids[i] || (i && state->ids[i] == state->ids[i - 1])) {
            fprintf(stderr, "invalid or duplicate template ID\n");
            return -1;
        }
    }
    return 0;
}

static int same_snapshot(const struct database_snapshot *a,
                         const struct database_snapshot *b)
{
    return a->database_id == b->database_id && a->count == b->count &&
           !memcmp(a->ids, b->ids, a->count * sizeof(a->ids[0]));
}

static int valid_wrapper(const uint8_t *blob, size_t len)
{
    /* fpcenu fpc_wrap_crypto: LE32 clear size, 32B integrity tag, 16B
     * encryption metadata, encrypted data. fpc_get_wrapped_size adds 52.
     * Verification/decryption stay inside the TA; do not compare ciphertext. */
    if (len <= 52)
        return 0;
    uint32_t clear_size = (uint32_t)blob[0] | (uint32_t)blob[1] << 8 |
                          (uint32_t)blob[2] << 16 | (uint32_t)blob[3] << 24;
    return clear_size == len - 52;
}

static int print_export(const char *device, const char *output_path)
{
    struct fpc_qsee *ctx = NULL;
    uint8_t *blob = NULL;
    size_t wrapped_size = 0;
    int rc = 1;

    int ret = fpc_qsee_open(device, "fpcenu", &ctx);
    if (ret) {
        fprintf(stderr, "%s: %s\n", device, strerror(-ret));
        return 1;
    }

    int32_t status = 0;
    ret = fpc_qsee_bio_init(ctx, &status);
    if (ret || status) {
        fprintf(stderr, "bio init: ret=%d status=%" PRId32 "\n", ret, status);
        goto out;
    }
    if (export_blob(ctx, &blob, &wrapped_size))
        goto out;
    if (!wrapped_size) {
        fprintf(stderr, "empty database blob\n");
        goto out;
    }
    if (output_path && write_file(output_path, blob, wrapped_size)) {
        fprintf(stderr, "write %s failed\n", output_path);
        goto out;
    }

    printf("{\"module\":4,\"wrapped_size\":%zu"
           ",\"fnv1a64\":\"0x%016" PRIx64 "\"",
           wrapped_size, fnv1a64(blob, wrapped_size));
    if (output_path)
        printf(",\"output\":\"%s\"", output_path);
    printf("}\n");
    rc = 0;

out:
    if (blob) {
        memset(blob, 0, wrapped_size);
        free(blob);
    }
    ret = fpc_qsee_close(ctx);
    if (ret) {
        fprintf(stderr, "close session: %s\n", strerror(-ret));
        rc = 1;
    }
    return rc;
}

static int roundtrip(const char *device, const char *output_path, int read_only)
{
    struct fpc_qsee *ctx = NULL;
    uint8_t *before = NULL;
    uint8_t *after = NULL;
    size_t before_len = 0;
    size_t after_len = 0;
    int rc = 1;
    struct database_snapshot original, preflight, restored;

    int ret = fpc_qsee_open(device, "fpcenu", &ctx);
    if (ret) {
        fprintf(stderr, "%s: %s\n", device, strerror(-ret));
        return 1;
    }

    int32_t status = 0;
    ret = fpc_qsee_bio_init(ctx, &status);
    if (ret || status) {
        fprintf(stderr, "bio init: ret=%d status=%" PRId32 "\n", ret, status);
        goto out;
    }
    if (snapshot(ctx, &original))
        goto out;
    if (export_blob(ctx, &before, &before_len))
        goto out;
    if (!before_len) {
        fprintf(stderr, "empty database blob\n");
        goto out;
    }
    printf("export: size=%zu fnv1a64=0x%016" PRIx64 "\n",
           before_len, fnv1a64(before, before_len));
    if (output_path && write_file(output_path, before, before_len)) {
        fprintf(stderr, "write %s failed\n", output_path);
        goto out;
    }

    /* A fresh encryption wrapper is expected. Establish stable semantic
     * metadata and valid wrapper lengths before importing the saved blob. */
    if (export_blob(ctx, &after, &after_len))
        goto out;
    printf("read-only re-export: size=%zu fnv1a64=0x%016" PRIx64 "\n",
           after_len, fnv1a64(after, after_len));
    if (output_path) {
        char *second_path = NULL;
        if (asprintf(&second_path, "%s.preflight", output_path) < 0)
            goto out;
        int save_ret = write_file(second_path, after, after_len);
        free(second_path);
        if (save_ret)
            goto out;
    }
    if (!valid_wrapper(before, before_len) || !valid_wrapper(after, after_len) ||
        before_len != after_len || snapshot(ctx, &preflight) ||
        !same_snapshot(&original, &preflight)) {
        fprintf(stderr, "Read-only metadata/format check failed; no import attempted.\n");
        goto out;
    }
    int byte_stable = !memcmp(before, after, before_len);
    printf("preflight: metadata_equal=true template_count=%zu ciphertext_equal=%s\n",
           original.count, byte_stable ? "true" : "false");
    if (read_only) {
        printf("{\"metadata_stable\":true,\"ciphertext_equal\":%s,"
               "\"import_attempted\":false}\n", byte_stable ? "true" : "false");
        rc = 0;
        goto out;
    }
    memset(after, 0, after_len);
    free(after);
    after = NULL;
    after_len = 0;

    status = 0;
    ret = fpc_qsee_db_load_blob(ctx, before, before_len, &status);
    if (ret || status) {
        fprintf(stderr, "db load: ret=%d status=%" PRId32 "\n", ret, status);
        goto out;
    }
    if (export_blob(ctx, &after, &after_len))
        goto out;
    char *after_path = NULL;
    if (asprintf(&after_path, "%s.after", output_path) < 0)
        goto out;
    int save_ret = write_file(after_path, after, after_len);
    free(after_path);
    if (save_ret)
        goto out;
    printf("re-export: size=%zu fnv1a64=0x%016" PRIx64 "\n",
           after_len, fnv1a64(after, after_len));
    if (!valid_wrapper(after, after_len) || before_len != after_len ||
        snapshot(ctx, &restored) || !same_snapshot(&original, &restored)) {
        fprintf(stderr, "DB round-trip metadata/format mismatch\n");
        goto out;
    }
    printf("{\"roundtrip\":true,\"wrapped_size\":%zu"
           ",\"metadata_equal\":true,\"template_count\":%zu"
           ",\"ciphertext_equal\":%s}\n",
           before_len, original.count,
           !memcmp(before, after, before_len) ? "true" : "false");
    rc = 0;

out:
    if (before) {
        memset(before, 0, before_len);
        free(before);
    }
    if (after) {
        memset(after, 0, after_len);
        free(after);
    }
    ret = fpc_qsee_close(ctx);
    if (ret) {
        fprintf(stderr, "close session: %s\n", strerror(-ret));
        rc = 1;
    }
    return rc;
}

int main(int argc, char **argv)
{
    if (argc >= 2 && (!strcmp(argv[1], "--roundtrip") ||
                      !strcmp(argv[1], "--check-export-stability"))) {
        int read_only = !strcmp(argv[1], "--check-export-stability");
        const char *device = "/dev/tee0";
        const char *output_path = NULL;
        if (argc == 3 && argv[2][0] == '/') {
            device = argv[2];
        } else if (argc == 4 && argv[2][0] == '/' && argv[3][0] == '/') {
            device = argv[2];
            output_path = argv[3];
        } else if (argc != 2) {
            fprintf(stderr,
                    "Usage: %s --roundtrip [/dev/teeN [backup-file]]\n",
                    argv[0]);
            return 2;
        }
        if (!output_path) {
            fprintf(stderr, "Usage: %s %s /dev/teeN /absolute/new-backup-file\n",
                    argv[0], argv[1]);
            return 2;
        }
        return roundtrip(device, output_path, read_only);
    }

    const char *device = "/dev/tee0";
    const char *output_path = NULL;
    if (argc == 2 && argv[1][0] == '/') {
        device = argv[1];
    } else if (argc == 3 && argv[1][0] == '/') {
        device = argv[1];
        output_path = argv[2];
    } else if (argc != 1) {
        fprintf(stderr, "Usage: %s [/dev/teeN [output-file]]\n", argv[0]);
        fprintf(stderr, "Exports the wrapped fpcenu database without modifying it.\n");
        return 2;
    }
    return print_export(device, output_path);
}
