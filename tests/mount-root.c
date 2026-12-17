/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2023 PHYTEC Messtechnik GmbH
 */

#include <glib.h>
#include <glib/gstdio.h>
#include <gio/gio.h>
#include <fcntl.h>
#include <unistd.h>
#include "helper.h"
#include "pu-error.h"
#include "pu-glib-compat.h"
#include "pu-mount.h"

#define MOUNT_POINT_BASENAME "partition"
#define MOUNT_POINT          PU_MOUNT_PREFIX "/" MOUNT_POINT_BASENAME
#define MOUNT_SOURCE         "data/root.ext4"

static void
test_create_mount_point(void)
{
    g_autoptr(GError) error = NULL;
    g_autofree gchar *mount_point;

    mount_point = pu_create_mount_point(MOUNT_POINT_BASENAME, &error);
    g_assert_nonnull(mount_point);
    g_assert_cmpstr(mount_point, ==, MOUNT_POINT);
    g_assert_no_error(error);
    g_assert_true(g_file_test(mount_point, G_FILE_TEST_IS_DIR));
    g_assert_cmpint(g_rmdir(mount_point), ==, 0);
}

static void
test_mount(CopyFileFixture *fixture,
           G_GNUC_UNUSED gconstpointer user_data)
{
    g_autofree gchar *cmd = NULL;
    g_autofree gchar *mount_point = NULL;
    gint wait_status;

    mount_point = g_dir_make_tmp("partup-XXXXXX", &fixture->error);
    g_assert_no_error(fixture->error);

    g_assert_true(pu_mount(g_file_get_path(fixture->file), mount_point,
                           NULL, NULL, &fixture->error));
    g_assert_no_error(fixture->error);

    cmd = g_strdup_printf("umount %s", mount_point);
    g_assert_true(g_spawn_command_line_sync(cmd, NULL, NULL, &wait_status, &fixture->error));
    g_assert_true(g_spawn_check_wait_status(wait_status, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_cmpint(g_rmdir(mount_point), ==, 0);
}

static void
test_mount_session(CopyFileFixture *fixture,
                   G_GNUC_UNUSED gconstpointer user_data)
{
    g_autofree gchar *source = g_file_get_path(fixture->file);
    g_autofree gchar *first_path = NULL;

    for (guint i = 0; i < 2; i++) {
        g_autofree gchar *path = NULL;
        g_autofree gchar *parent = NULL;
        PuMountSession *session;

        session = pu_mount_session_open(source, "ext4", "ro,loop", &fixture->error);
        g_assert_no_error(fixture->error);
        g_assert_nonnull(session);

        path = g_strdup(pu_mount_session_get_path(session));
        parent = g_path_get_dirname(path);
        g_assert_true(pu_mount_session_close(session, &fixture->error));
        g_assert_no_error(fixture->error);
        g_assert_cmpstr(parent, ==, PU_MOUNT_PREFIX);
        g_assert_false(g_file_test(path, G_FILE_TEST_EXISTS));

        if (i == 0)
            first_path = g_steal_pointer(&path);
        else
            g_assert_cmpstr(path, !=, first_path);
    }
}

static void
copy_file_setup_session(CopyFileFixture *fixture,
                        G_GNUC_UNUSED gconstpointer user_data)
{
    copy_file_setup(fixture, MOUNT_SOURCE);
}

static void
test_mount_session_busy(CopyFileFixture *fixture,
                        gconstpointer user_data)
{
    gboolean preserve_error = GPOINTER_TO_INT(user_data);
    g_autofree gchar *source = g_file_get_path(fixture->file);
    g_autofree gchar *path = NULL;
    g_autoptr(GError) error = NULL;
    GError *original = NULL;
    PuMountSession *session;
    gint fd;
    gboolean closed;
    gboolean kept_path;

    session = pu_mount_session_open(source, "ext4", "ro,loop", &fixture->error);
    g_assert_no_error(fixture->error);
    g_assert_nonnull(session);

    path = g_strdup(pu_mount_session_get_path(session));
    /* Keep a reference to the mounted directory so unmount returns EBUSY. */
    fd = g_open(path, O_RDONLY | O_DIRECTORY, 0);
    g_assert_cmpint(fd, >=, 0);

    if (preserve_error) {
        g_set_error_literal(&error, PU_ERROR, PU_ERROR_FAILED, "Input failed");
        original = error;
        g_test_expect_message("partup-mount", G_LOG_LEVEL_WARNING,
                              "*Failed unmounting*");
    }
    closed = pu_mount_session_close(session, &error);
    kept_path = g_file_test(path, G_FILE_TEST_IS_DIR);

    g_assert_cmpint(close(fd), ==, 0);
    if (kept_path) {
        g_assert_true(pu_umount(path, &fixture->error));
        g_assert_no_error(fixture->error);
        g_assert_cmpint(g_rmdir(path), ==, 0);
    }

    g_assert_false(closed);
    g_assert_true(kept_path);
    if (preserve_error) {
        g_test_assert_expected_messages();
        g_assert_true(error == original);
        g_assert_error(error, PU_ERROR, PU_ERROR_FAILED);
        g_assert_cmpstr(error->message, ==, "Input failed");
    } else {
        g_assert_error(error, PU_ERROR, PU_ERROR_MOUNT);
    }
}

static void
test_umount(CopyFileFixture *fixture,
            G_GNUC_UNUSED gconstpointer user_data)
{
    g_autofree gchar *mount_point = NULL;
    g_autofree gchar *cmd = NULL;
    gint wait_status;

    mount_point = g_dir_make_tmp("partup-XXXXXX", &fixture->error);
    g_assert_no_error(fixture->error);

    cmd = g_strdup_printf("mount %s %s", g_file_get_path(fixture->file),
                          mount_point);

    g_assert_true(g_spawn_command_line_sync(cmd, NULL, NULL, &wait_status, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_true(g_spawn_check_wait_status(wait_status, &fixture->error));
    g_assert_no_error(fixture->error);

    g_assert_true(pu_umount(mount_point, &fixture->error));
    g_assert_no_error(fixture->error);

    g_assert_cmpint(g_rmdir(mount_point), ==, 0);
}

static void
test_device_mounted_false(EmptyDeviceFixture *fixture,
                          G_GNUC_UNUSED gconstpointer user_data)
{
    gboolean is_mounted;

    /* Test unpartitioned device */
    g_assert_true(pu_device_mounted(fixture->loop_dev, &is_mounted, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_false(is_mounted);

    create_partition(fixture->loop_dev, &fixture->error);
    g_assert_no_error(fixture->error);

    /* Test partitioned device */
    g_assert_true(pu_device_mounted(fixture->loop_dev, &is_mounted, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_false(is_mounted);
}

static void
test_device_mounted_true(EmptyDeviceFixture *fixture,
                         G_GNUC_UNUSED gconstpointer user_data)
{
    gboolean is_mounted;
    g_autofree gchar *mount_point = NULL;

    mount_point = g_dir_make_tmp("partup-XXXXXX", &fixture->error);
    g_assert_no_error(fixture->error);

    create_partition(fixture->loop_dev, &fixture->error);
    g_assert_no_error(fixture->error);

    g_assert_true(pu_mount(g_strdup_printf("%sp1", fixture->loop_dev),
                           mount_point, NULL, NULL, &fixture->error));
    g_assert_no_error(fixture->error);

    g_assert_true(pu_device_mounted(fixture->loop_dev, &is_mounted, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_true(is_mounted);

    g_assert_true(pu_umount(mount_point, &fixture->error));
    g_assert_no_error(fixture->error);

    g_assert_cmpint(g_rmdir(mount_point), ==, 0);
}

static void
test_umount_all(EmptyDeviceFixture *fixture,
                G_GNUC_UNUSED gconstpointer user_data)
{
    gboolean is_mounted;
    g_autofree gchar *mount_point = NULL;

    mount_point = g_dir_make_tmp("partup-XXXXXX", &fixture->error);
    g_assert_no_error(fixture->error);

    create_partition(fixture->loop_dev, &fixture->error);
    g_assert_no_error(fixture->error);

    g_assert_true(pu_mount(g_strdup_printf("%sp1", fixture->loop_dev),
                           mount_point, NULL, NULL, &fixture->error));
    g_assert_no_error(fixture->error);

    g_assert_true(pu_device_mounted(fixture->loop_dev, &is_mounted, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_true(is_mounted);

    g_assert_true(pu_umount_all(fixture->loop_dev, &fixture->error));
    g_assert_no_error(fixture->error);

    g_assert_true(pu_device_mounted(fixture->loop_dev, &is_mounted, &fixture->error));
    g_assert_no_error(fixture->error);
    g_assert_false(is_mounted);

    g_assert_cmpint(g_rmdir(mount_point), ==, 0);
}


int
main(int argc,
     char *argv[])
{
    /* Skip tests when not run as root */
    if (getuid() != 0)
        return 77;

    g_test_init(&argc, &argv, NULL);

#ifdef PARTUP_TEST_SRCDIR
    g_chdir(PARTUP_TEST_SRCDIR);
#endif

    g_test_add_func("/mount/create_mount_point", test_create_mount_point);
    g_test_add("/mount/mount", CopyFileFixture, MOUNT_SOURCE, copy_file_setup,
               test_mount, copy_file_teardown);
    g_test_add("/mount/session/unique", CopyFileFixture, MOUNT_SOURCE,
               copy_file_setup, test_mount_session, copy_file_teardown);
    g_test_add("/mount/session/busy", CopyFileFixture, GINT_TO_POINTER(FALSE),
               copy_file_setup_session, test_mount_session_busy, copy_file_teardown);
    g_test_add("/mount/session/busy-with-error", CopyFileFixture, GINT_TO_POINTER(TRUE),
               copy_file_setup_session, test_mount_session_busy, copy_file_teardown);
    g_test_add("/mount/umount", CopyFileFixture, MOUNT_SOURCE, copy_file_setup,
               test_umount, copy_file_teardown);
    g_test_add("/mount/device_mounted_false", EmptyDeviceFixture, NULL, empty_device_set_up,
               test_device_mounted_false, empty_device_tear_down);
    g_test_add("/mount/device_mounted_true", EmptyDeviceFixture, NULL, empty_device_set_up,
               test_device_mounted_true, empty_device_tear_down);
    g_test_add("/mount/umount_all", EmptyDeviceFixture, NULL, empty_device_set_up,
               test_umount_all, empty_device_tear_down);

    return g_test_run();
}
