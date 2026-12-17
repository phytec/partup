/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 PHYTEC Messtechnik GmbH
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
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

typedef enum {
    FS_EMPTY,
    FS_COPY_TWICE,
    FS_ARCHIVE_AND_COPY,
    FS_IMAGE_ONLY,
    FS_IMAGE_AND_COPY,
    FS_IMAGE_VERIFY_FAILURE,
    FS_EXTRACT_FAILURE,
    FS_COPY_FAILURE,
    FS_VERIFY_FAILURE,
    FS_VERIFY_AND_CLOSE_FAILURE,
    FS_CLOSE_FAILURE,
} FilesystemCase;

typedef struct {
    gchar *mount_path;
    const gchar *tmp;
    guint formats;
    guint updates;
    guint mounts;
    guint closes;
    const gchar *expected_first;
    const gchar *expected_second;
    gboolean close_fails;
} FilesystemFixture;

#define TEST_VOLUME_NODE "test-volume"

/* Only device operations are faked. File handling and verification run
 * against ordinary files in the fixture's temporary directory. */
static FilesystemFixture *filesystem_fixture;

static gboolean
fake_mkfs(const gchar *node,
          G_GNUC_UNUSED const gchar *extra_args,
          G_GNUC_UNUSED GError **error)
{
    g_assert_cmpstr(node, ==, TEST_VOLUME_NODE);
    g_assert_cmpuint(filesystem_fixture->mounts, ==, 0);
    g_assert_cmpuint(filesystem_fixture->formats++, ==, 0);
    return TRUE;
}

static gboolean
fake_update(const gchar *node,
            const gchar *path,
            G_GNUC_UNUSED GError **error)
{
    g_assert_cmpstr(node, ==, TEST_VOLUME_NODE);
    g_assert_true(g_file_test(path, G_FILE_TEST_IS_REGULAR));
    g_assert_cmpuint(filesystem_fixture->mounts, ==, 0);
    filesystem_fixture->updates++;
    return TRUE;
}

static PuMountSession *
fake_mount_open(const gchar *source,
                const gchar *type,
                const gchar *options,
                GError **error)
{
    FilesystemFixture *f = filesystem_fixture;

    g_assert_cmpstr(source, ==, TEST_VOLUME_NODE);
    g_assert_cmpstr(type, ==, "ubifs");
    g_assert_null(options);
    g_assert_cmpuint(f->mounts++, ==, 0);
    f->mount_path = g_build_filename(f->tmp, "mount-XXXXXX", NULL);
    g_assert_nonnull(g_mkdtemp(f->mount_path));
    g_assert_no_error(error ? *error : NULL);
    return (PuMountSession *) f;
}

static const gchar *
fake_mount_path(const PuMountSession *session)
{
    g_assert_true((gconstpointer) session == filesystem_fixture);
    return filesystem_fixture->mount_path;
}

static void
assert_mounted_file(const gchar *mount_path,
                    const gchar *filename)
{
    if (filename) {
        g_autofree gchar *path = g_build_filename(mount_path, filename, NULL);

        g_assert_true(g_file_test(path, G_FILE_TEST_IS_REGULAR));
    }
}

static gboolean
fake_mount_close(PuMountSession *session,
                 GError **error)
{
    FilesystemFixture *f = filesystem_fixture;

    g_assert_true((gpointer) session == f);
    g_assert_cmpuint(f->closes++, ==, 0);
    g_assert_true(g_file_test(f->mount_path, G_FILE_TEST_IS_DIR));
    if (f->close_fails) {
        if (error && !*error)
            g_set_error_literal(error, PU_ERROR, PU_ERROR_MOUNT, "Unmount failed");
        return FALSE;
    }

    assert_mounted_file(f->mount_path, f->expected_first);
    assert_mounted_file(f->mount_path, f->expected_second);
    remove_tree(f->mount_path);
    return TRUE;
}

static void
ubi_write_filesystem(gconstpointer user_data)
{
    static const PuUbiFilesystemOps ops = {
        .mkfs = fake_mkfs,
        .update = fake_update,
        .mount_open = fake_mount_open,
        .mount_path = fake_mount_path,
        .mount_close = fake_mount_close,
    };
    FilesystemCase test = GPOINTER_TO_INT(user_data);
    g_autoptr(GError) error = NULL;
    g_autofree gchar *tmp = g_dir_make_tmp("partup-ubifs-XXXXXX", &error);
    g_autofree gchar *first = NULL;
    g_autofree gchar *second = NULL;
    g_autofree gchar *input_dir = NULL;
    g_autoptr(GList) inputs = NULL;
    FilesystemFixture fixture = {
        .tmp = tmp,
        .close_fails = test == FS_CLOSE_FAILURE || test == FS_VERIFY_AND_CLOSE_FAILURE,
    };
    PuUbiVolume volume = { .name = "../volume", .filesystem = "ubifs" };
    PuUbiVolumeInput a = { .filename = "first.bin", .md5sum = "", .sha256sum = "" };
    PuUbiVolumeInput b = { .filename = "second.bin", .md5sum = "", .sha256sum = "" };
    gboolean has_image = test == FS_IMAGE_ONLY || test == FS_IMAGE_AND_COPY ||
                         test == FS_IMAGE_VERIFY_FAILURE;
    gboolean expect_mount = test != FS_EMPTY && test != FS_IMAGE_VERIFY_FAILURE;
    gboolean success;

    g_assert_no_error(error);
    if (has_image)
        a.filename = "first.ubifs";
    if (test == FS_IMAGE_VERIFY_FAILURE)
        a.sha256sum = "intentionally incorrect";
    if (test == FS_EXTRACT_FAILURE)
        b.filename = "invalid.tar";
    else if (test == FS_COPY_FAILURE)
        b.filename = a.filename; /* Copying to the same destination again fails. */
    else if (test == FS_VERIFY_FAILURE || test == FS_VERIFY_AND_CLOSE_FAILURE)
        b.sha256sum = "intentionally incorrect";

    if (test == FS_COPY_TWICE) {
        a.filename = "target/Image";
        b.filename = "rootfs.tar.gz.backup";
        input_dir = g_build_filename(tmp, "target", NULL);
        g_assert_cmpint(g_mkdir(input_dir, 0700), ==, 0);
        fixture.expected_first = "Image";
        fixture.expected_second = b.filename;
    } else if (test == FS_ARCHIVE_AND_COPY) {
        a.filename = "archive.TAR";
        fixture.expected_first = "lorem.txt";
        fixture.expected_second = b.filename;
    } else if (test == FS_IMAGE_AND_COPY) {
        fixture.expected_second = b.filename;
    }

    first = g_build_filename(tmp, a.filename, NULL);
    second = g_build_filename(tmp, b.filename, NULL);
    if (test == FS_ARCHIVE_AND_COPY) {
        g_autofree gchar *source = g_test_build_filename(G_TEST_DIST, "data", "lorem.tar", NULL);
        g_autofree gchar *contents = NULL;
        gsize length;

        g_assert_true(g_file_get_contents(source, &contents, &length, &error));
        g_assert_no_error(error);
        g_assert_true(g_file_set_contents(first, contents, length, &error));
    } else {
        g_assert_true(g_file_set_contents(first, "first", -1, &error));
    }
    g_assert_no_error(error);
    if (test != FS_IMAGE_ONLY && test != FS_COPY_FAILURE) {
        g_assert_true(g_file_set_contents(second, "not an archive", -1, &error));
        g_assert_no_error(error);
    }

    if (test != FS_EMPTY) {
        inputs = g_list_prepend(NULL, &a);
        if (test != FS_IMAGE_ONLY && test != FS_IMAGE_VERIFY_FAILURE)
            inputs = g_list_append(inputs, &b);
    }
    volume.input = inputs;

    filesystem_fixture = &fixture;
    success = pu_ubi_write_volume_filesystem(&volume, TEST_VOLUME_NODE, tmp,
                                             FALSE, &ops, &error);
    filesystem_fixture = NULL;

    g_assert_cmpuint(fixture.formats, ==, has_image ? 0 : 1);
    g_assert_cmpuint(fixture.updates, ==, has_image && expect_mount ? 1 : 0);
    g_assert_cmpuint(fixture.mounts, ==, expect_mount ? 1 : 0);
    g_assert_cmpuint(fixture.closes, ==, expect_mount ? 1 : 0);
    if (expect_mount) {
        g_assert_cmpint(g_file_test(fixture.mount_path, G_FILE_TEST_EXISTS), ==,
                        fixture.close_fails);
    }

    switch (test) {
    case FS_EMPTY:
    case FS_COPY_TWICE:
    case FS_ARCHIVE_AND_COPY:
    case FS_IMAGE_ONLY:
    case FS_IMAGE_AND_COPY:
        g_assert_no_error(error);
        g_assert_true(success);
        break;
    case FS_EXTRACT_FAILURE:
        g_assert_false(success);
        g_assert_nonnull(error);
        g_assert_true(g_str_has_prefix(error->message, "Failed extracting file 'invalid.tar'"));
        break;
    case FS_COPY_FAILURE:
        g_assert_false(success);
        g_assert_error(error, G_IO_ERROR, G_IO_ERROR_EXISTS);
        g_assert_true(g_str_has_prefix(error->message, "Failed copying file 'first.bin'"));
        break;
    case FS_IMAGE_VERIFY_FAILURE:
    case FS_VERIFY_FAILURE:
    case FS_VERIFY_AND_CLOSE_FAILURE:
        g_assert_false(success);
        g_assert_error(error, PU_ERROR, PU_ERROR_CHECKSUM);
        break;
    case FS_CLOSE_FAILURE:
        g_assert_false(success);
        g_assert_error(error, PU_ERROR, PU_ERROR_MOUNT);
        break;
    }

    remove_tree(tmp);
    g_free(fixture.mount_path);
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

    g_test_add_data_func("/ubi/filesystem/empty", GINT_TO_POINTER(FS_EMPTY),
                         ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/copy-twice", GINT_TO_POINTER(FS_COPY_TWICE),
                         ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/archive-and-copy",
                         GINT_TO_POINTER(FS_ARCHIVE_AND_COPY), ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/image-only", GINT_TO_POINTER(FS_IMAGE_ONLY),
                         ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/image-and-copy", GINT_TO_POINTER(FS_IMAGE_AND_COPY),
                         ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/image-verify-failure",
                         GINT_TO_POINTER(FS_IMAGE_VERIFY_FAILURE), ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/extract-failure", GINT_TO_POINTER(FS_EXTRACT_FAILURE),
                         ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/copy-failure", GINT_TO_POINTER(FS_COPY_FAILURE),
                         ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/verify-failure", GINT_TO_POINTER(FS_VERIFY_FAILURE),
                         ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/verify-and-close-failure",
                         GINT_TO_POINTER(FS_VERIFY_AND_CLOSE_FAILURE), ubi_write_filesystem);
    g_test_add_data_func("/ubi/filesystem/close-failure", GINT_TO_POINTER(FS_CLOSE_FAILURE),
                         ubi_write_filesystem);

    int ret = g_test_run();

    sysfs_teardown();

    return ret;
}
