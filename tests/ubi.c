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

    /* Devices for capacity tests with various attribute states. */
    make_device("ubi3");
    write_attr("ubi3", "mtd_num", "3\n");
    write_attr("ubi3", "leb_size", "1024\n");
    write_attr("ubi3", "avail_eraseblocks", "0\n");

    make_device("ubi_no_leb");
    write_attr("ubi_no_leb", "avail_eraseblocks", "10\n");

    make_device("ubi_no_avail");
    write_attr("ubi_no_avail", "leb_size", "1024\n");

    make_device("ubi_bad_leb");
    write_attr("ubi_bad_leb", "leb_size", "not-a-number\n");
    write_attr("ubi_bad_leb", "avail_eraseblocks", "10\n");

    make_device("ubi_neg_leb");
    write_attr("ubi_neg_leb", "leb_size", "-1\n");
    write_attr("ubi_neg_leb", "avail_eraseblocks", "10\n");

    make_device("ubi_neg_avail");
    write_attr("ubi_neg_avail", "leb_size", "1024\n");
    write_attr("ubi_neg_avail", "avail_eraseblocks", "-3\n");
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
    g_autoptr(GError) error = NULL;
    g_autofree gchar *ubi_node = NULL;

    g_assert_true(pu_ubi_find_device(sysfs_dir, 5, &ubi_node, &error));
    g_assert_no_error(error);
    g_assert_nonnull(ubi_node);
    g_assert_cmpstr(ubi_node, ==, "/dev/ubi1");

    g_clear_pointer(&ubi_node, g_free);

    g_assert_true(pu_ubi_find_device(sysfs_dir, 2, &ubi_node, &error));
    g_assert_no_error(error);
    g_assert_nonnull(ubi_node);
    g_assert_cmpstr(ubi_node, ==, "/dev/ubi0");
}

static void
ubi_find_device_not_attached(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *ubi_node = NULL;

    /* No simulated device is attached to MTD 99. This is not an error. */
    g_assert_true(pu_ubi_find_device(sysfs_dir, 99, &ubi_node, &error));
    g_assert_no_error(error);
    g_assert_null(ubi_node);

    /* The device with the unparsable mtd_num attribute must not match. */
    g_assert_true(pu_ubi_find_device(sysfs_dir, 0, &ubi_node, &error));
    g_assert_no_error(error);
    g_assert_null(ubi_node);
}

static void
ubi_find_device_missing_sysfs(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *ubi_node = NULL;
    g_autofree gchar *missing = NULL;

    missing = g_build_filename(sysfs_dir, "does-not-exist", NULL);
    g_assert_false(pu_ubi_find_device(missing, 2, &ubi_node, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_DISCOVER);
    g_assert_null(ubi_node);
}

static void
ubi_get_capacity(void)
{
    g_autoptr(GError) error = NULL;
    gint64 leb_size = 0;
    gint64 available = 0;

    g_assert_true(pu_ubi_get_capacity(sysfs_dir, "/dev/ubi0", &leb_size,
                                      &available, &error));
    g_assert_no_error(error);
    g_assert_cmpint(leb_size, ==, 2496);
    g_assert_cmpint(available, ==, 128);
}

static void
ubi_get_capacity_zero_avail(void)
{
    g_autoptr(GError) error = NULL;
    gint64 leb_size = 0;
    gint64 available = 0;

    g_assert_true(pu_ubi_get_capacity(sysfs_dir, "/dev/ubi3", &leb_size,
                                      &available, &error));
    g_assert_no_error(error);
    g_assert_cmpint(leb_size, ==, 1024);
    g_assert_cmpint(available, ==, 0);
}

static void
ubi_get_capacity_failure(const gchar *device,
                         GQuark domain,
                         gint code)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *ubi_node = NULL;
    gint64 leb_size = 0;
    gint64 available = 0;

    ubi_node = g_strdup_printf("/dev/%s", device);
    g_assert_false(pu_ubi_get_capacity(sysfs_dir, ubi_node, &leb_size,
                                       &available, &error));
    g_assert_error(error, domain, code);
}

static void
ubi_get_capacity_missing_leb_size(void)
{
    ubi_get_capacity_failure("ubi_no_leb", G_FILE_ERROR, G_FILE_ERROR_NOENT);
}

static void
ubi_get_capacity_missing_avail_eraseblocks(void)
{
    ubi_get_capacity_failure("ubi_no_avail", G_FILE_ERROR, G_FILE_ERROR_NOENT);
}

static void
ubi_get_capacity_malformed_leb_size(void)
{
    ubi_get_capacity_failure("ubi_bad_leb", PU_ERROR, PU_ERROR_FAILED);
}

static void
ubi_get_capacity_negative_leb_size(void)
{
    ubi_get_capacity_failure("ubi_neg_leb", PU_ERROR, PU_ERROR_UBI_FORMAT);
}

static void
ubi_get_capacity_negative_avail_eraseblocks(void)
{
    ubi_get_capacity_failure("ubi_neg_avail", PU_ERROR, PU_ERROR_UBI_FORMAT);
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
    g_test_add_func("/ubi/get-capacity", ubi_get_capacity);
    g_test_add_func("/ubi/get-capacity/zero-avail", ubi_get_capacity_zero_avail);
    g_test_add_func("/ubi/get-capacity/missing-leb-size",
                    ubi_get_capacity_missing_leb_size);
    g_test_add_func("/ubi/get-capacity/missing-avail-eraseblocks",
                    ubi_get_capacity_missing_avail_eraseblocks);
    g_test_add_func("/ubi/get-capacity/malformed-leb-size",
                    ubi_get_capacity_malformed_leb_size);
    g_test_add_func("/ubi/get-capacity/negative-leb-size",
                    ubi_get_capacity_negative_leb_size);
    g_test_add_func("/ubi/get-capacity/negative-avail-eraseblocks",
                    ubi_get_capacity_negative_avail_eraseblocks);

    int ret = g_test_run();

    sysfs_teardown();

    return ret;
}
