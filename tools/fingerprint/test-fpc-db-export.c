/* SPDX-License-Identifier: MIT */
/* Check semantic restoration and fail before import on unstable metadata. */
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define main exporter_main
#include "fpc-db-export.c"
#undef main

static unsigned int exports;
static unsigned int loads;
static int unstable;
static int mismatch;
static int init_error;
static int bad_format;
static int preflight_changed;
static unsigned int snapshots;

int fpc_qsee_bio_get_database_id(struct fpc_qsee *ctx, uint64_t *id,
                                 int32_t *status)
{
    assert(ctx);
    snapshots++;
    *id = 123;
    *status = 0;
    return 0;
}

int fpc_qsee_bio_enumerate_ids(struct fpc_qsee *ctx, uint32_t *ids,
                               size_t *count, int32_t *status)
{
    assert(ctx && *count >= 2);
    ids[0] = 20;
    ids[1] = ((mismatch && loads) || (preflight_changed && snapshots > 1)) ? 31 : 30;
    *count = 2;
    *status = 0;
    return 0;
}

int fpc_qsee_open(const char *device, const char *ta, struct fpc_qsee **ctx)
{
    (void)device;
    assert(!strcmp(ta, "fpcenu"));
    *ctx = (struct fpc_qsee *)(uintptr_t)1;
    return 0;
}

int fpc_qsee_close(struct fpc_qsee *ctx)
{
    assert(ctx);
    return 0;
}

int fpc_qsee_bio_init(struct fpc_qsee *ctx, int32_t *status)
{
    assert(ctx);
    *status = init_error;
    return 0;
}

int fpc_qsee_db_store_blob(struct fpc_qsee *ctx, void **blob, size_t *len,
                           int32_t *status)
{
    assert(ctx);
    unsigned char *data = malloc(89);
    assert(data);
    memset(data, unstable ? (int)exports : 0, 89);
    memset(data, 0, 4);
    data[0] = bad_format ? 38 : 37;
    exports++;
    *blob = data;
    *len = 89;
    *status = 0;
    return 0;
}

int fpc_qsee_db_load_blob(struct fpc_qsee *ctx, const void *blob,
                          size_t len, int32_t *status)
{
    assert(ctx && blob && len == 89);
    assert(exports == 2);
    loads++;
    *status = 0;
    return 0;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    char directory[] = "/tmp/fpc-db-export-test-XXXXXX";
    assert(mkdtemp(directory));
    char path[256];
    assert(snprintf(path, sizeof(path), "%s/backup", directory) > 0);
    unstable = !strcmp(argv[1], "unstable");
    mismatch = !strcmp(argv[1], "mismatch");
    init_error = !strcmp(argv[1], "init-error") ? -123 : 0;
    bad_format = !strcmp(argv[1], "bad-format");
    preflight_changed = !strcmp(argv[1], "preflight-changed");
    int readonly = !strcmp(argv[1], "readonly");
    int collision = !strcmp(argv[1], "existing-backup");
    if (collision)
        assert(write_file(path, (const uint8_t *)"keep", 4) == 0);
    int result = roundtrip("/dev/tee0", path, readonly);
    if (init_error || collision || bad_format || preflight_changed) {
        assert(result == 1 && loads == 0);
    } else if (readonly) {
        assert(result == 0 && loads == 0 && exports == 2);
    } else if (mismatch) {
        assert(result == 1 && loads == 1 && exports == 3);
    } else {
        assert(result == 0 && loads == 1 && exports == 3);
    }
    if (!init_error) {
        struct stat st;
        assert(stat(path, &st) == 0 && (st.st_mode & 0777) == 0600);
    }
    if (collision) {
        char saved[4];
        FILE *file = fopen(path, "rb");
        assert(file && fread(saved, 1, 4, file) == 4);
        assert(!memcmp(saved, "keep", 4));
        assert(fclose(file) == 0);
    }
    unlink(path);
    char suffix[280];
    assert(snprintf(suffix, sizeof(suffix), "%s.preflight", path) > 0);
    unlink(suffix);
    assert(snprintf(suffix, sizeof(suffix), "%s.after", path) > 0);
    unlink(suffix);
    assert(rmdir(directory) == 0);
    return 0;
}
