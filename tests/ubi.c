/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 PHYTEC Messtechnik GmbH
 */

#include <glib.h>
#include <glib/gstdio.h>
#include "pu-error.h"
#include "pu-ubi.h"

/*
 * A simulated /sys/class/ubi directory tree, created in a temporary
 * directory. No real UBI or MTD device is ever accessed by these tests.
 */
static gchar *sysfs_dir = NULL;

static void
write_attr(const gchar *device,
           const gchar *attr,
           const gchar *value)
{
    g_autofree gchar *path = NULL;

    path = g_build_filename(sysfs_dir, device, attr, NULL);
    g_assert_true(g_file_set_contents(path, value, -1, NULL));
}

static void
make_device(const gchar *device)
{
    g_autofree gchar *path = NULL;

    path = g_build_filename(sysfs_dir, device, NULL);
    g_assert_cmpint(g_mkdir_with_parents(path, 0755), ==, 0);
}

static void
remove_tree(const gchar *path)
{
    g_autoptr(GDir) dir = NULL;
    const gchar *name;

    dir = g_dir_open(path, 0, NULL);
    if (dir) {
        while ((name = g_dir_read_name(dir)) != NULL) {
            g_autofree gchar *child = g_build_filename(path, name, NULL);

            remove_tree(child);
        }
    }

    g_remove(path);
}

static void
sysfs_setup(void)
{
    g_autoptr(GError) error = NULL;
    gchar *tmp = NULL;

    tmp = g_dir_make_tmp("partup-ubi-sysfs-XXXXXX", &error);
    g_assert_no_error(error);
    g_assert_nonnull(tmp);
    sysfs_dir = tmp;

    /* Two UBI devices attached to MTD 2 and MTD 5. */
    make_device("ubi0");
    write_attr("ubi0", "mtd_num", "2\n");
    write_attr("ubi0", "leb_size", "2496\n");
    write_attr("ubi0", "avail_eraseblocks", "128\n");

    make_device("ubi1");
    write_attr("ubi1", "mtd_num", "5\n");
    write_attr("ubi1", "leb_size", "4096\n");
    write_attr("ubi1", "avail_eraseblocks", "64\n");

    /* A UBI volume device, which must never match a device lookup. */
    make_device("ubi0_0");
    write_attr("ubi0_0", "name", "rootfs\n");

    /* A device with an unparsable mtd_num attribute. */
    make_device("ubi2");
    write_attr("ubi2", "mtd_num", "not-a-number\n");
}

static void
sysfs_teardown(void)
{
    remove_tree(sysfs_dir);
    g_free(sysfs_dir);
    sysfs_dir = NULL;
}

static void
ubi_find_device_by_mtd_num(void)
{
    g_autofree gchar *ubi_node = NULL;

    ubi_node = pu_ubi_find_device(sysfs_dir, 5);
    g_assert_nonnull(ubi_node);
    g_assert_cmpstr(ubi_node, ==, "/dev/ubi1");

    g_clear_pointer(&ubi_node, g_free);

    ubi_node = pu_ubi_find_device(sysfs_dir, 2);
    g_assert_nonnull(ubi_node);
    g_assert_cmpstr(ubi_node, ==, "/dev/ubi0");
}

static void
ubi_find_device_not_attached(void)
{
    g_autofree gchar *ubi_node = NULL;

    /* No simulated device is attached to MTD 99. */
    ubi_node = pu_ubi_find_device(sysfs_dir, 99);
    g_assert_null(ubi_node);

    /* The device with the unparsable mtd_num attribute must not match. */
    ubi_node = pu_ubi_find_device(sysfs_dir, 0);
    g_assert_null(ubi_node);
}

static void
ubi_find_device_missing_sysfs(void)
{
    g_autofree gchar *ubi_node = NULL;
    g_autofree gchar *missing = NULL;

    missing = g_build_filename(sysfs_dir, "does-not-exist", NULL);
    ubi_node = pu_ubi_find_device(missing, 2);
    g_assert_null(ubi_node);
}

int
main(int argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

    sysfs_setup();
    g_test_add_func("/ubi/find-device/by-mtd-num", ubi_find_device_by_mtd_num);
    g_test_add_func("/ubi/find-device/not-attached", ubi_find_device_not_attached);
    g_test_add_func("/ubi/find-device/missing-sysfs", ubi_find_device_missing_sysfs);

    int ret = g_test_run();

    sysfs_teardown();

    return ret;
}
