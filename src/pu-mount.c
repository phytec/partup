/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2023 PHYTEC Messtechnik GmbH
 */

#define G_LOG_DOMAIN "partup-mount"

#include <glib.h>
#include <glib/gstdio.h>
#include <errno.h>
#include <fcntl.h>
#include <libmount.h>
#include <sys/types.h>
#include <sys/stat.h>
#include "pu-error.h"
#include "pu-utils.h"
#include "pu-mount.h"

struct _PuMountSession {
    gchar *path;
    gboolean mounted;
};

gchar *
pu_create_mount_point(const gchar *name,
                      GError **error)
{
    gchar *mount_point = g_build_filename(PU_MOUNT_PREFIX, name, NULL);

    g_return_val_if_fail(error == NULL || *error == NULL, NULL);

    if (g_file_test(mount_point, G_FILE_TEST_IS_DIR)) {
        g_debug("Mount point '%s' already exists", mount_point);
        return mount_point;
    }

    if (g_mkdir_with_parents(mount_point, S_IRWXU | S_IRWXG | S_IROTH | S_IXOTH) < 0) {
        g_set_error(error, PU_ERROR, PU_ERROR_FAILED,
                    "Failed creating mount point '%s', errno %u",
                    mount_point, errno);
        return NULL;
    }

    return mount_point;
}

static GPtrArray *
pu_find_mounted(const gchar *device)
{
    struct libmnt_context *ctx;
    struct libmnt_table *tb;
    struct libmnt_iter *itr;
    struct libmnt_fs *fs;
    g_autofree gchar *pattern;
    g_autoptr(GPtrArray) mounted = g_ptr_array_new_with_free_func(g_free);

    g_return_val_if_fail(g_strcmp0(device, "") > 0, NULL);

    ctx = mnt_new_context();
    if (!ctx)
        return NULL;

    if (mnt_context_get_mtab(ctx, &tb)) {
        mnt_free_context(ctx);
        return NULL;
    }

    itr = mnt_new_iter(MNT_ITER_FORWARD);
    if (!itr) {
        mnt_free_context(ctx);
        return NULL;
    }

    pattern = pu_device_get_partition_pattern(device, NULL);
    if (!pattern)
        return NULL;

    while (mnt_table_next_fs(tb, itr, &fs) == 0) {
        const gchar *src = mnt_fs_get_source(fs);
        if (g_regex_match_simple(pattern, src, 0, 0)) {
            g_debug("Partition '%s' is mounted", src);
            g_ptr_array_add(mounted, g_strdup(src));
        }
    }

    mnt_free_iter(itr);
    mnt_free_context(ctx);

    return g_steal_pointer(&mounted);
}

static gboolean
pu_mount_full(const gchar *source,
              const gchar *mount_point,
              const gchar *type,
              const gchar *options,
              gboolean *mounted,
              GError **error)
{
    gint ret;
    gint status;
    struct libmnt_context *ctx;

    g_return_val_if_fail(g_strcmp0(source, "") > 0, FALSE);
    g_return_val_if_fail(g_strcmp0(mount_point, "") > 0, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    g_debug("Mounting %s on %s", source, mount_point);

    ctx = mnt_new_context();
    if (!ctx) {
        g_set_error(error, PU_ERROR, PU_ERROR_MOUNT,
                    "Failed creating mount context while mounting '%s' to '%s'",
                    source, mount_point);
        return FALSE;
    }

    mnt_context_set_target(ctx, mount_point);
    mnt_context_set_source(ctx, source);
    if (g_strcmp0(type, "") > 0)
        mnt_context_set_fstype_pattern(ctx, type);
    if (g_strcmp0(options, "") > 0)
        mnt_context_append_options(ctx, options);

    ret = mnt_context_mount(ctx);
    status = mnt_context_get_status(ctx);
    /* The mount itself may succeed even if a later libmount step fails. */
    if (mounted)
        *mounted = status == 1;
    if (ret || status != 1) {
        g_set_error(error, PU_ERROR, PU_ERROR_MOUNT,
                    "Failed mounting '%s' to '%s': ret %d, status %d",
                    source, mount_point, ret, status);
        mnt_free_context(ctx);
        return FALSE;
    }

    mnt_free_context(ctx);
    return TRUE;
}

gboolean
pu_mount(const gchar *source,
         const gchar *mount_point,
         const gchar *type,
         const gchar *options,
         GError **error)
{
    return pu_mount_full(source, mount_point, type, options, NULL, error);
}

gboolean
pu_umount(const gchar *mount_point,
          GError **error)
{
    gint ret;
    gint status;
    struct libmnt_context *ctx;

    g_return_val_if_fail(g_strcmp0(mount_point, "") > 0, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    g_debug("Unmounting %s", mount_point);

    ctx = mnt_new_context();
    if (!ctx) {
        g_set_error(error, PU_ERROR, PU_ERROR_MOUNT,
                    "Failed creating mount context while unmounting '%s'",
                    mount_point);
        return FALSE;
    }
    mnt_context_set_target(ctx, mount_point);
    ret = mnt_context_umount(ctx);
    status = mnt_context_get_status(ctx);
    if (ret || status != 1) {
        g_set_error(error, PU_ERROR, PU_ERROR_MOUNT,
                    "Failed unmounting '%s': ret %d, status %d",
                    mount_point, ret, status);
        mnt_free_context(ctx);
        return FALSE;
    }

    mnt_free_context(ctx);
    return TRUE;
}

PuMountSession *
pu_mount_session_open(const gchar *source,
                      const gchar *type,
                      const gchar *options,
                      GError **error)
{
    g_autofree gchar *path = g_strdup(PU_MOUNT_PREFIX "/mount-XXXXXX");
    PuMountSession *session;

    g_return_val_if_fail(g_strcmp0(source, "") > 0, NULL);
    g_return_val_if_fail(error == NULL || *error == NULL, NULL);

    if (g_mkdir_with_parents(PU_MOUNT_PREFIX, 0755) < 0) {
        g_set_error(error, PU_ERROR, PU_ERROR_MOUNT,
                    "Failed creating mount prefix '%s': %s",
                    PU_MOUNT_PREFIX, g_strerror(errno));
        return NULL;
    }

    if (!g_mkdtemp(path)) {
        g_set_error(error, PU_ERROR, PU_ERROR_MOUNT,
                    "Failed creating temporary mount point under '%s': %s",
                    PU_MOUNT_PREFIX, g_strerror(errno));
        return NULL;
    }

    session = g_new0(PuMountSession, 1);
    session->path = g_steal_pointer(&path);
    if (!pu_mount_full(source, session->path, type, options, &session->mounted,
                       error)) {
        pu_mount_session_close(session, error);
        return NULL;
    }

    return session;
}

const gchar *
pu_mount_session_get_path(const PuMountSession *session)
{
    g_return_val_if_fail(session != NULL, NULL);

    return session->path;
}

gboolean
pu_mount_session_close(PuMountSession *session,
                       GError **error)
{
    g_autoptr(GError) cleanup_error = NULL;

    if (!session)
        return TRUE;

    if (!session->mounted || pu_umount(session->path, &cleanup_error)) {
        if (g_rmdir(session->path) < 0) {
            g_set_error(&cleanup_error, PU_ERROR, PU_ERROR_MOUNT,
                        "Failed removing temporary mount point '%s': %s",
                        session->path, g_strerror(errno));
        }
    }

    g_free(session->path);
    g_free(session);

    if (cleanup_error) {
        if (error && !*error)
            g_propagate_error(error, g_steal_pointer(&cleanup_error));
        else
            g_warning("%s", cleanup_error->message);
        return FALSE;
    }

    return TRUE;
}

gboolean
pu_umount_all(const gchar *device,
              GError **error)
{
    g_autoptr(GPtrArray) mounted = NULL;

    g_return_val_if_fail(g_strcmp0(device, "") > 0, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    mounted = pu_find_mounted(device);
    if (!mounted) {
        g_set_error(error, PU_ERROR, PU_ERROR_MOUNT,
                    "Failed finding mounted partitions of '%s'", device);
        return FALSE;
    }

    for (guint i = 0; i < mounted->len; i++) {
        if (!pu_umount(mounted->pdata[i], error))
            return FALSE;
    }

    return TRUE;
}

gboolean
pu_device_mounted(const gchar *device,
                  gboolean *is_mounted,
                  GError **error)
{
    g_autoptr(GPtrArray) mounted = NULL;

    g_return_val_if_fail(g_strcmp0(device, "") > 0, FALSE);

    mounted = pu_find_mounted(device);
    if (!mounted) {
        g_set_error(error, PU_ERROR, PU_ERROR_MOUNT,
                    "Failed checking if device '%s' is mounted", device);
        return FALSE;
    }

    *is_mounted = mounted->len > 0;

    return TRUE;
}
