/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 PHYTEC Messtechnik GmbH
 */

#ifndef PARTUP_UBI_H
#define PARTUP_UBI_H

#include "pu-config.h"
#include "pu-mount.h"

typedef enum {
    /* Dynamic volumes are the default UBI volume type and may be resized. */
    PU_UBI_VOLUME_TYPE_DYNAMIC = 0,
    /* Static volumes have a fixed size and may be read directly by a
     * bootloader, without mapping the whole volume into memory first. */
    PU_UBI_VOLUME_TYPE_STATIC
} PuUbiVolumeType;

typedef struct _PuUbiVolumeInput {
    gchar *filename;
    gchar *md5sum;
    gchar *sha256sum;

    /* Internal members */
    goffset _size;
} PuUbiVolumeInput;
typedef struct _PuUbiVolume {
    gchar *name;
    gint64 size;
    PuUbiVolumeType type;
    gchar *filesystem;
    gchar *mkfs_extra_args;
    gboolean expand;
    GList *input;
} PuUbiVolume;

/* Device operations used when populating a UBIFS volume. */
typedef struct {
    gboolean (*mkfs)(const gchar *node, const gchar *extra_args, GError **error);
    gboolean (*update)(const gchar *node, const gchar *path, GError **error);
    PuMountSession *(*mount_open)(const gchar *source, const gchar *type,
                                  const gchar *options, GError **error);
    const gchar *(*mount_path)(const PuMountSession *session);
    gboolean (*mount_close)(PuMountSession *session, GError **error);
} PuUbiFilesystemOps;

gboolean pu_ubi_write_volume_filesystem(const PuUbiVolume *volume,
                                        const gchar *volume_node,
                                        const gchar *prefix,
                                        gboolean skip_checksums,
                                        const PuUbiFilesystemOps *ops,
                                        GError **error);

/* On success, the caller owns *volumes. On failure, it remains NULL. */
gboolean pu_ubi_parse_volumes(GHashTable *ubi,
                              const gchar *prefix,
                              GList **volumes,
                              GError **error);
void pu_ubi_volumes_free(GList *volumes);

gboolean pu_ubi_find_device(const gchar *sysfs_dir,
                            guint mtd_num,
                            gchar **ubi_node,
                            GError **error);
gboolean pu_ubi_get_ubi_node(guint mtd_devnum,
                             gchar **ubi_node,
                             GError **error);
gboolean pu_ubi_get_capacity(const gchar *sysfs_dir,
                             const gchar *ubi_node,
                             gint64 *leb_size,
                             gint64 *eraseblocks_available,
                             GError **error);
gboolean pu_ubi_detach(guint mtd_devnum,
                       GError **error);
gboolean pu_ubi_format(const gchar *mtd_path,
                       GError **error);
gboolean pu_ubi_attach(guint mtd_devnum,
                       gchar **ubi_node,
                       GError **error);
/* Validate all reservations and direct inputs, and return bytes per expander. */
gboolean pu_ubi_plan_volumes(const GList *volumes,
                             gint64 leb_size,
                             gint64 available_lebs,
                             gint64 *expanding_size,
                             GError **error);
gboolean pu_ubi_create_volumes(const gchar *ubi_node,
                               GList *volumes,
                               GError **error);
gboolean pu_ubi_write_volumes(const gchar *ubi_node,
                              GList *volumes,
                              const gchar *prefix,
                              gboolean skip_checksums,
                              GError **error);

#endif /* PARTUP_UBI_H */
