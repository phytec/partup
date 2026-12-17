/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2023 PHYTEC Messtechnik GmbH
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include "helper.h"
#include "pu-glib-compat.h"
#include "pu-utils.h"
#include "pu-error.h"

static void
test_spawn_argv(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *tmp = g_dir_make_tmp("partup-XXXXXX", &error);
    g_autofree gchar *path = NULL;

    g_assert_no_error(error);
    path = g_build_filename(tmp, "file 'with' \"quotes\" $;*.bin", NULL);
    const gchar *argv[] = { "test", "-f", path, NULL };

    g_assert_false(pu_spawn_argv_sync(argv, &error));
    g_assert_error(error, G_SPAWN_EXIT_ERROR, 1);
    g_assert_true(g_str_has_prefix(error->message, "Command 'test' failed:"));
    g_clear_error(&error);

    g_assert_true(g_file_set_contents(path, "data", -1, &error));
    g_assert_no_error(error);
    g_assert_true(pu_spawn_argv_sync(argv, &error));
    g_assert_no_error(error);

    g_assert_cmpint(g_remove(path), ==, 0);
    g_assert_cmpint(g_rmdir(tmp), ==, 0);
}

static void
test_archive_extract(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *tmp = g_dir_make_tmp("partup-XXXXXX", &error);
    const gchar *archive_name = "archive: 'with' \"quotes\" $;*.tar";
    g_autofree gchar *cwd = g_get_current_dir();
    g_autofree gchar *archive = NULL;
    g_autofree gchar *dest = NULL;
    g_autofree gchar *out_file = NULL;
    g_autoptr(GFile) source = g_file_new_for_path("data/lorem.tar");
    g_autoptr(GFile) copy = NULL;

    g_assert_no_error(error);
    archive = g_build_filename(tmp, archive_name, NULL);
    dest = g_build_filename(tmp, "output 'dir' $;", NULL);
    g_assert_cmpint(g_mkdir(dest, 0700), ==, 0);
    copy = g_file_new_for_path(archive);
    g_assert_true(g_file_copy(source, copy, G_FILE_COPY_NONE, NULL, NULL, NULL,
                              &error));
    g_assert_no_error(error);

    out_file = g_build_filename(dest, "lorem.txt", NULL);

    g_assert_cmpint(g_chdir(tmp), ==, 0);
    gboolean extracted = pu_archive_extract(archive_name, dest, &error);
    g_assert_cmpint(g_chdir(cwd), ==, 0);
    g_assert_no_error(error);
    g_assert_true(extracted);
    g_assert_true(g_file_test(out_file, G_FILE_TEST_IS_REGULAR));

    g_assert_cmpint(g_remove(out_file), ==, 0);
    g_assert_cmpint(g_rmdir(dest), ==, 0);
    g_assert_cmpint(g_remove(archive), ==, 0);
    g_assert_cmpint(g_rmdir(tmp), ==, 0);
}

static void
test_make_filesystem(EmptyFileFixture *fixture,
                     G_GNUC_UNUSED gconstpointer user_data)
{
    g_autofree gchar *cmd = NULL;
    g_autofree gchar *output = NULL;
    gint wait_status;

    g_assert_true(pu_make_filesystem(g_file_get_path(fixture->file), "ext4",
                  "test", NULL, &fixture->error));
    g_assert_no_error(fixture->error);

    cmd = g_strdup_printf("blkid -o value -s TYPE %s", g_file_get_path(fixture->file));
    g_assert_true(g_spawn_command_line_sync(cmd, &output, NULL,
                                            &wait_status, &fixture->error));
    g_assert_true(g_spawn_check_wait_status(wait_status, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_nonnull(strstr(output, "ext4"));

    cmd = g_strdup_printf("blkid -o value -s LABEL %s", g_file_get_path(fixture->file));
    g_assert_true(g_spawn_command_line_sync(cmd, &output, NULL,
                                            &wait_status, &fixture->error));
    g_assert_true(g_spawn_check_wait_status(wait_status, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_nonnull(strstr(output, "test"));
}

static void
test_set_ext_label(EmptyFileFixture *fixture,
                   G_GNUC_UNUSED gconstpointer user_data)
{
    g_autofree gchar *cmd = NULL;
    g_autofree gchar *output = NULL;
    gint wait_status;

    g_assert_true(pu_make_filesystem(g_file_get_path(fixture->file), "ext4",
                  "", NULL, &fixture->error));
    g_assert_no_error(fixture->error);

    g_assert_true(pu_set_ext_label(g_file_get_path(fixture->file), "test",
                  &fixture->error));
    g_assert_no_error(fixture->error);

    cmd = g_strdup_printf("blkid -o value -s LABEL %s", g_file_get_path(fixture->file));
    g_assert_true(g_spawn_command_line_sync(cmd, &output, NULL,
                                            &wait_status, &fixture->error));
    g_assert_true(g_spawn_check_wait_status(wait_status, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_nonnull(strstr(output, "test"));
}

static void
test_write_raw(EmptyFileFixture *fixture,
               G_GNUC_UNUSED gconstpointer user_data)
{
    g_autofree gchar *cmd = NULL;
    g_autofree gchar *output = NULL;
    gint wait_status;
    PedDevice device;
    device.sector_size = 512;

    g_assert_true(pu_write_raw("data/root.ext4", g_file_get_path(fixture->file),
                  &device, 0, 0, 0, &fixture->error));
    g_assert_no_error(fixture->error);

    cmd = g_strdup_printf("blkid -o value -s TYPE %s", g_file_get_path(fixture->file));
    g_assert_true(g_spawn_command_line_sync(cmd, &output, NULL,
                                            &wait_status, &fixture->error));
    g_assert_true(g_spawn_check_wait_status(wait_status, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_nonnull(strstr(output, "ext4"));
}

static void
test_write_raw_input_offset(EmptyFileFixture *fixture,
                            G_GNUC_UNUSED gconstpointer user_data)
{
    PedDevice device;
    device.sector_size = 512;
    g_assert_true(pu_write_raw("data/root.ext4", g_file_get_path(fixture->file),
                  &device, 2, 0, 0, &fixture->error));
    g_assert_no_error(fixture->error);
}

static void
test_path_from_filename(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *path = pu_path_from_filename("lorem.txt", "data", &error);
    g_assert_no_error(error);
    g_assert_cmpstr("data/lorem.txt", ==, path);
}

static void
test_path_from_filename_empty(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *path = pu_path_from_filename("", "data", &error);
    g_assert_error(error, PU_ERROR, PU_ERROR_FAILED);
    g_assert_null(path);
}

static void
test_device_get_partition_path_mmc(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *path = pu_device_get_partition_path("/dev/mmcblk0", 1, &error);
    g_assert_no_error(error);
    g_assert_cmpstr("/dev/mmcblk0p1", ==, path);
}

static void
test_device_get_partition_path_sd(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *path = pu_device_get_partition_path("/dev/sda", 3, &error);
    g_assert_no_error(error);
    g_assert_cmpstr("/dev/sda3", ==, path);
}

static void
test_device_get_partition_path_fail(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *path = pu_device_get_partition_path("/dev/null", 3, &error);
    g_assert_error(error, PU_ERROR, PU_ERROR_FAILED);
    g_assert_null(path);
}

static void
test_str_pre_remove(void)
{
    g_autofree gchar *in = g_strdup("partup");

    g_assert_cmpstr(pu_str_pre_remove(in, 4), ==, "up");
    g_assert_cmpstr(in, ==, "up");
}

static void
test_device_get_partition_pattern(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *pattern;

    pattern = pu_device_get_partition_pattern("/dev/mmcblk0", &error);
    g_assert_no_error(error);
    g_assert_true(g_regex_match_simple(pattern, "/dev/mmcblk0", 0, 0));
    g_assert_true(g_regex_match_simple(pattern, "/dev/mmcblk0p1", 0, 0));
    g_free(pattern);

    pattern = pu_device_get_partition_pattern("/dev/loop1", &error);
    g_assert_no_error(error);
    g_assert_true(g_regex_match_simple(pattern, "/dev/loop1p1", 0, 0));
    g_assert_false(g_regex_match_simple(pattern, "/dev/loop10", 0, 0));
    g_free(pattern);

    pattern = pu_device_get_partition_pattern("/dev/sda", &error);
    g_assert_no_error(error);
    g_assert_true(g_regex_match_simple(pattern, "/dev/sda1", 0, 0));
    g_assert_false(g_regex_match_simple(pattern, "/dev/sdb1", 0, 0));
}

static void
test_is_ext234_image(void)
{
    g_assert_true(pu_is_ext234_image("data/root.ext4"));
    g_assert_false(pu_is_ext234_image("data/random.bin"));
    g_assert_false(pu_is_ext234_image("data/file-zero.txt"));
    g_assert_false(pu_is_ext234_image("data/file-integer.txt"));
    g_assert_false(pu_is_ext234_image("data/lorem.tar"));
    g_assert_false(pu_is_ext234_image("data/lorem.txt"));
}

static void
test_classify_input(void)
{
    const struct {
        const gchar *path;
        PuInputType type;
    } cases[] = {
        { "rootfs.tar", PU_INPUT_ARCHIVE },
        { "rootfs.tar.gz", PU_INPUT_ARCHIVE },
        { "rootfs.tar.xz", PU_INPUT_ARCHIVE },
        { "rootfs.tar.bz2", PU_INPUT_ARCHIVE },
        { "rootfs.tar.zst", PU_INPUT_ARCHIVE },
        { "rootfs.tar.lz", PU_INPUT_ARCHIVE },
        { "rootfs.tar.lzma", PU_INPUT_ARCHIVE },
        { "rootfs.tar.lzo", PU_INPUT_ARCHIVE },
        { "rootfs.tar.Z", PU_INPUT_ARCHIVE },
        { "path/rootfs.TGZ", PU_INPUT_ARCHIVE },
        { "rootfs.tbz", PU_INPUT_ARCHIVE },
        { "rootfs.tbz2", PU_INPUT_ARCHIVE },
        { "rootfs.txz", PU_INPUT_ARCHIVE },
        { "rootfs.tzst", PU_INPUT_ARCHIVE },
        { "rootfs.tlz", PU_INPUT_ARCHIVE },
        { "rootfs.taz", PU_INPUT_ARCHIVE },
        { "rootfs.tar.ubifs", PU_INPUT_UBIFS_IMAGE },
        { "path/rootfs.ubifs", PU_INPUT_UBIFS_IMAGE },
        { "rootfs.UBIFS", PU_INPUT_FILE },
        { "startup.sh", PU_INPUT_FILE },
        { "target.bin", PU_INPUT_FILE },
        { "/tmp/target/Image", PU_INPUT_FILE },
        { "bundles.tar.gz/Image", PU_INPUT_FILE },
        { "rootfs.ubifs/Image", PU_INPUT_FILE },
        { "rootfs.ubifs.backup", PU_INPUT_FILE },
        { "rootfs.tar.gz.backup", PU_INPUT_FILE },
        { "rootfs.tar.unknown", PU_INPUT_FILE },
    };

    for (gsize i = 0; i < G_N_ELEMENTS(cases); i++) {
        g_test_message("Classifying %s", cases[i].path);
        g_assert_cmpint(pu_classify_input(cases[i].path), ==, cases[i].type);
    }
}

int
main(int argc,
     char *argv[])
{
    g_test_init(&argc, &argv, NULL);

#ifdef PARTUP_TEST_SRCDIR
    g_chdir(PARTUP_TEST_SRCDIR);
#endif

    g_test_add_func("/utils/classify_input", test_classify_input);
    g_test_add_func("/utils/spawn_argv", test_spawn_argv);
    g_test_add_func("/utils/archive_extract", test_archive_extract);
    g_test_add("/utils/make_filesystem", EmptyFileFixture, "file", empty_file_set_up,
               test_make_filesystem, empty_file_tear_down);
    g_test_add("/utils/set_ext_label", EmptyFileFixture, "file", empty_file_set_up,
               test_set_ext_label, empty_file_tear_down);
    g_test_add("/utils/write_raw", EmptyFileFixture, "file", empty_file_set_up,
               test_write_raw, empty_file_tear_down);
    g_test_add("/utils/write_raw_input_offset", EmptyFileFixture, "file", empty_file_set_up,
               test_write_raw_input_offset, empty_file_tear_down);
    g_test_add_func("/utils/path_from_filename", test_path_from_filename);
    g_test_add_func("/utils/path_from_filename_empty", test_path_from_filename_empty);
    g_test_add_func("/utils/device_get_partition_path_mmc",
                    test_device_get_partition_path_mmc);
    g_test_add_func("/utils/device_get_partition_path_sd",
                    test_device_get_partition_path_sd);
    g_test_add_func("/utils/device_get_partition_path_fail",
                    test_device_get_partition_path_fail);
    g_test_add_func("/utils/str_pre_remove", test_str_pre_remove);
    g_test_add_func("/utils/device_get_partition_pattern", test_device_get_partition_pattern);
    g_test_add_func("/utils/is_ext234_image", test_is_ext234_image);

    return g_test_run();
}
