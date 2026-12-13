// SPDX-License-Identifier: BSD-2-Clause
#include "qsee_supplicant.h"
#include <errno.h>

static int probe_only(struct qs_store *store, void *buf, size_t size)
{
    (void)store; (void)buf; (void)size;
    return -ENOSYS;
}

const struct qs_service qs_builtin_services[] = {
	{ 11, 0x5000, probe_only, NULL },
	{ 4352, 0x5000, probe_only, NULL },
	{ 8192, 0x6400, probe_only, NULL },
	{ 12288, 0x5000, probe_only, NULL },
	{ 16384, 0x5000, probe_only, NULL },
	{ 36864, 0x5000, probe_only, NULL },
	{ 45056, 0x5000, probe_only, NULL },
	{ QS_FS_SERVICE_ID, QS_FS_BUFFER_SIZE, qs_fs_dispatch, qs_fs_reset },
	{ QS_GPFS_SERVICE_ID, QS_GPFS_BUFFER_SIZE, qs_gpfs_dispatch, NULL },
};

const size_t qs_builtin_service_count =
	sizeof(qs_builtin_services) / sizeof(qs_builtin_services[0]);
