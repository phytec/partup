/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2023 PHYTEC Messtechnik GmbH
 */

#ifndef PARTUP_MOUNT_H
#define PARTUP_MOUNT_H

#include <glib.h>

#define PU_MOUNT_PREFIX "/run/partup"

typedef struct _PuMountSession PuMountSession;

PuMountSession * pu_mount_session_open(const gchar *source,
                                       const gchar *type,
                                       const gchar *options,
                                       GError **error);
/* The mount point is owned by the session and valid until close. */
const gchar * pu_mount_session_get_path(const PuMountSession *session);
/* Consumes session (NULL is allowed). Reports cleanup success independently
 * of any existing *error, which is preserved. */
gboolean pu_mount_session_close(PuMountSession *session,
                                 GError **error);

gchar * pu_create_mount_point(const gchar *name,
                              GError **error);
gboolean pu_mount(const gchar *source,
                  const gchar *mount_point,
                  const gchar *type,
                  const gchar *options,
                  GError **error);
gboolean pu_umount(const gchar *mount_point,
                   GError **error);
gboolean pu_umount_all(const gchar *device,
                       GError **error);
gboolean pu_device_mounted(const gchar *device,
                           gboolean *is_mounted,
                           GError **error);

#endif /* PARTUP_MOUNT_H */
