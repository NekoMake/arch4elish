// SPDX-License-Identifier: GPL-2.0-only
/* Temporary diagnostic module for the exact elish 7.2.0/0013 kernel.
 * The registered buffer must remain alive while TZ can write to it.
 * Deliberately no module_exit(): successful registration pins this module
 * until a normal reboot. Never force-unload it.
 */
#include <linux/module.h>
#include <linux/debugfs.h>
#include <linux/err.h>
#include <linux/fs.h>
#include <linux/kprobes.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/firmware/qcom/qcom_tzmem.h>
#include "qcom_scm.h"

#define LOG_SIZE 0x8000
static struct qcom_tzmem_pool *log_pool;
static void *log_buffer;
static struct dentry *log_dir;

static ssize_t log_read(struct file *f, char __user *buf, size_t count,
                       loff_t *pos)
{
    return simple_read_from_buffer(buf, count, pos, log_buffer, LOG_SIZE);
}

static const struct file_operations log_fops = {
    .owner = THIS_MODULE,
    .open = simple_open,
    .read = log_read,
    .llseek = default_llseek,
};

static int __init elish_qsee_log_init(void)
{
    struct qcom_tzmem_pool_config config = {
        .initial_size = LOG_SIZE,
        .policy = QCOM_TZMEM_POLICY_STATIC,
    };
    struct kprobe probe = { .symbol_name = "qcom_scm_call" };
    int (*scm_call)(struct device *, const struct qcom_scm_desc *,
                    struct qcom_scm_res *);
    struct qcom_scm_desc desc = {
        .owner = 50, .svc = 1, .cmd = 6,
        .arginfo = QCOM_SCM_ARGS(2, QCOM_SCM_RW, QCOM_SCM_VAL),
    };
    struct qcom_scm_res result = {};
    struct device_node *node;
    struct device *dev;
    struct dentry *file;
    phys_addr_t phys;
    int ret;

    /* Use the kernel's normal SCM marshalling and mutex, with its exact
     * private descriptor header. Resolve its non-exported entry only for
     * this development kernel; remove the probe before invoking it.
     */
    ret = register_kprobe(&probe);
    if (ret)
        return ret;
    scm_call = (void *)probe.addr;
    unregister_kprobe(&probe);

    node = of_find_compatible_node(NULL, NULL, "qcom,scm");
    if (!node)
        return -ENODEV;
    dev = bus_find_device_by_of_node(&platform_bus_type, node);
    of_node_put(node);
    if (!dev)
        return -ENODEV;

    log_pool = qcom_tzmem_pool_new(&config);
    if (IS_ERR(log_pool)) {
        ret = PTR_ERR(log_pool);
        goto put_dev;
    }
    log_buffer = qcom_tzmem_alloc(log_pool, LOG_SIZE, GFP_KERNEL);
    if (!log_buffer) {
        ret = -ENOMEM;
        goto free_pool;
    }
    memset(log_buffer, 0, LOG_SIZE);
    phys = qcom_tzmem_to_phys(log_buffer);
    if (!phys || upper_32_bits(phys)) {
        ret = -ERANGE;
        goto free_buffer;
    }
    log_dir = debugfs_create_dir("elish_qsee_log", NULL);
    if (IS_ERR_OR_NULL(log_dir)) {
        ret = log_dir ? PTR_ERR(log_dir) : -ENOMEM;
        goto free_buffer;
    }
    file = debugfs_create_file("raw", 0400, log_dir, NULL, &log_fops);
    if (IS_ERR_OR_NULL(file)) {
        ret = file ? PTR_ERR(file) : -ENOMEM;
        goto remove_debugfs;
    }

    /* Xiaomi elish tz_log.c: SCM_QSEEOS_FNID(1, 6), arginfo=0x22,
     * args=(coherent shared buffer, 32768). First four bytes hold two
     * u16 fields (wrap and offset); the rest is the text ring.
     */
    desc.args[0] = phys;
    desc.args[1] = LOG_SIZE;
    ret = scm_call(dev, &desc, &result);
    pr_info("elish_qsee_log: register phys=%pa bytes=%u ret=%d result=%lld\n",
            &phys, LOG_SIZE, ret, (s64)result.result[0]);
    if (ret || result.result[0]) {
        if (!ret)
            ret = -EIO;
        goto remove_debugfs;
    }
    put_device(dev);
    pr_info("elish_qsee_log: root-only raw ring ready; retained until reboot\n");
    return 0;

remove_debugfs:
    debugfs_remove_recursive(log_dir);
free_buffer:
    qcom_tzmem_free(log_buffer);
free_pool:
    qcom_tzmem_pool_free(log_pool);
put_dev:
    put_device(dev);
    return ret;
}

module_init(elish_qsee_log_init);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Temporary elish QSEE diagnostic log ring (reboot lifetime)");
