/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 PHYTEC Messtechnik GmbH
 */

#define G_LOG_DOMAIN "partup-ubi"

#include <glib.h>
#include <mtd/ubi-user.h>
#include "pu-checksum.h"
#include "pu-error.h"
#include "pu-file.h"
#include "pu-hashtable.h"
#include "pu-mount.h"
#include "pu-utils.h"
#include "pu-ubi.h"
#include "pu-unit.h"

static void
pu_ubi_volume_input_free(PuUbiVolumeInput *input)
{
    if (!input)
        return;

    g_free(input->filename);
    g_free(input->md5sum);
    g_free(input->sha256sum);
    g_free(input);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(PuUbiVolumeInput, pu_ubi_volume_input_free)

static void
pu_ubi_volume_free(PuUbiVolume *volume)
{
    if (!volume)
        return;

    g_free(volume->name);
    g_free(volume->filesystem);
    g_free(volume->mkfs_extra_args);
    g_list_free_full(volume->input, (GDestroyNotify) pu_ubi_volume_input_free);
    g_free(volume);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC(PuUbiVolume, pu_ubi_volume_free)

void
pu_ubi_volumes_free(GList *volumes)
{
    g_list_free_full(volumes, (GDestroyNotify) pu_ubi_volume_free);
}

typedef GList PuUbiVolumeList;
G_DEFINE_AUTOPTR_CLEANUP_FUNC(PuUbiVolumeList, pu_ubi_volumes_free)

static gboolean
pu_ubi_parse_volume_input(GHashTable *mapping,
                          const gchar *prefix,
                          PuUbiVolume *volume,
                          GError **error)
{
    PuConfigValue *value_input;
    GList *input_list;

    g_return_val_if_fail(mapping != NULL, FALSE);
    g_return_val_if_fail(volume != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    value_input = g_hash_table_lookup(mapping, "input");

    if (!value_input) {
        g_debug("No entry 'input' found. Skipping...");
        return TRUE;
    }

    if (value_input->type != PU_CONFIG_VALUE_TYPE_SEQUENCE) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                    "'input' of volume '%s' does not contain a sequence",
                    volume->name);
        return FALSE;
    }
    input_list = value_input->data.sequence;

    if (!volume->filesystem && input_list && input_list->next) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                    "Volume '%s' without a filesystem accepts at most one input",
                    volume->name);
        return FALSE;
    }

    for (GList *i = input_list; i != NULL; i = i->next) {
        PuConfigValue *v = i->data;
        g_autoptr(PuUbiVolumeInput) in = NULL;
        g_autofree gchar *path = NULL;
        goffset size;

        if (v->type != PU_CONFIG_VALUE_TYPE_MAPPING) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "'input' of volume '%s' does not contain sequence "
                        "of mappings", volume->name);
            return FALSE;
        }

        PuConfigValue *filename = g_hash_table_lookup(v->data.mapping, "filename");
        if (!filename || filename->type != PU_CONFIG_VALUE_TYPE_STRING ||
            !*filename->data.string) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "Input of volume '%s' must have a non-empty string filename",
                        volume->name);
            return FALSE;
        }

        if (volume->filesystem && i != input_list &&
            pu_classify_input(filename->data.string) == PU_INPUT_UBIFS_IMAGE) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "UBIFS image '%s' must be the first input of volume '%s'",
                        filename->data.string, volume->name);
            return FALSE;
        }

        in = g_new0(PuUbiVolumeInput, 1);
        in->filename = g_strdup(filename->data.string);
        in->md5sum = pu_hash_table_lookup_string(v->data.mapping, "md5sum", "");
        in->sha256sum = pu_hash_table_lookup_string(v->data.mapping, "sha256sum", "");

        path = pu_path_from_filename(in->filename, prefix, error);
        if (path == NULL) {
            g_prefix_error(error, "Failed parsing input filename for volume '%s': ",
                           volume->name);
            return FALSE;
        }

        size = pu_file_get_size(path, error);
        if (size == 0) {
            g_prefix_error(error, "Failed retrieving file size of input '%s' "
                           "for volume '%s': ", in->filename, volume->name);
            return FALSE;
        }
        in->_size = size;

        g_debug("Parsed volume input: filename=%s md5sum=%s sha256sum=%s",
                in->filename, in->md5sum, in->sha256sum);

        volume->input = g_list_prepend(volume->input, g_steal_pointer(&in));
    }

    volume->input = g_list_reverse(volume->input);

    return TRUE;
}

static gboolean
pu_ubi_parse_volume_size(GHashTable *mapping,
                         PuUbiVolume *volume,
                         GError **error)
{
    PuConfigValue *size = g_hash_table_lookup(mapping, "size");

    if (volume->expand) {
        if (size) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "Volume '%s' cannot specify both 'size' and 'expand: true'",
                        volume->name);
            return FALSE;
        }
        return TRUE;
    }

    if (!size) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                    "Volume '%s' is missing a size", volume->name);
        return FALSE;
    }

    if (size->type == PU_CONFIG_VALUE_TYPE_INTEGER_10 ||
        size->type == PU_CONFIG_VALUE_TYPE_INTEGER_16) {
        volume->size = size->data.integer;
    } else if (size->type == PU_CONFIG_VALUE_TYPE_STRING) {
        if (!pu_unit_parse_bytes(size->data.string, &volume->size))
            volume->size = 0;
    }

    if (volume->size <= 0) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                    "Volume '%s' must specify a valid positive size", volume->name);
        return FALSE;
    }

    return TRUE;
}

gboolean
pu_ubi_parse_volumes(GHashTable *ubi,
                     const gchar *prefix,
                     GList **volumes,
                     GError **error)
{
    PuConfigValue *value_volumes;
    GList *volumes_list;
    g_autoptr(PuUbiVolumeList) parsed = NULL;
    g_autoptr(GHashTable) names = NULL;

    g_return_val_if_fail(ubi != NULL, FALSE);
    g_return_val_if_fail(volumes != NULL, FALSE);
    g_return_val_if_fail(*volumes == NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    value_volumes = g_hash_table_lookup(ubi, "volumes");
    if (!value_volumes) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                    "'ubi' is missing a 'volumes' sequence");
        return FALSE;
    }

    if (value_volumes->type != PU_CONFIG_VALUE_TYPE_SEQUENCE) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                    "'volumes' is not a sequence");
        return FALSE;
    }
    volumes_list = value_volumes->data.sequence;

    if (!volumes_list) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                    "'volumes' does not contain any volumes");
        return FALSE;
    }

    names = g_hash_table_new(g_str_hash, g_str_equal);
    for (GList *p = volumes_list; p != NULL; p = p->next) {
        PuConfigValue *v = p->data;
        g_autoptr(PuUbiVolume) volume = NULL;
        g_autofree gchar *type_str = NULL;

        if (v->type != PU_CONFIG_VALUE_TYPE_MAPPING) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "'volumes' does not contain sequence of mappings");
            return FALSE;
        }

        PuConfigValue *name = g_hash_table_lookup(v->data.mapping, "name");
        if (!name || name->type != PU_CONFIG_VALUE_TYPE_STRING || !*name->data.string) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "Volume must have a non-empty string name");
            return FALSE;
        }
        if (strlen(name->data.string) > UBI_MAX_VOLUME_NAME) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "Volume name '%s' exceeds %d bytes",
                        name->data.string, UBI_MAX_VOLUME_NAME);
            return FALSE;
        }
        if (!g_hash_table_add(names, name->data.string)) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "Duplicate volume name '%s'", name->data.string);
            return FALSE;
        }

        PuConfigValue *expand = g_hash_table_lookup(v->data.mapping, "expand");
        if (expand && expand->type != PU_CONFIG_VALUE_TYPE_BOOLEAN) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "'expand' of volume '%s' must be a boolean", name->data.string);
            return FALSE;
        }

        volume = g_new0(PuUbiVolume, 1);
        volume->name = g_strdup(name->data.string);
        volume->mkfs_extra_args = pu_hash_table_lookup_string(v->data.mapping,
                                                              "mkfs-extra-args", NULL);
        volume->expand = expand && expand->data.boolean;

        type_str = pu_hash_table_lookup_string(v->data.mapping, "type", "dynamic");
        if (g_str_equal(type_str, "dynamic")) {
            volume->type = PU_UBI_VOLUME_TYPE_DYNAMIC;
        } else if (g_str_equal(type_str, "static")) {
            volume->type = PU_UBI_VOLUME_TYPE_STATIC;
        } else {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "Volume '%s' of invalid type '%s' specified",
                        volume->name, type_str);
            return FALSE;
        }

        /* Only dynamic volumes can hold a filesystem. Their default
         * filesystem is UBIFS, static volumes have none by default. */
        if (g_hash_table_contains(v->data.mapping, "filesystem"))
            volume->filesystem = pu_hash_table_lookup_string(v->data.mapping,
                                                             "filesystem", NULL);
        else if (volume->type == PU_UBI_VOLUME_TYPE_DYNAMIC)
            volume->filesystem = g_strdup("ubifs");

        if (volume->filesystem && !g_str_equal(volume->filesystem, "ubifs")) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                        "Filesystem type '%s' of volume '%s' is not supported",
                        volume->filesystem, volume->name);
            return FALSE;
        }

        if (volume->type == PU_UBI_VOLUME_TYPE_STATIC) {
            if (volume->expand) {
                g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                            "Static volume '%s' cannot be expanded", volume->name);
                return FALSE;
            }

            if (volume->filesystem) {
                g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                            "Static volume '%s' cannot have a filesystem",
                            volume->name);
                return FALSE;
            }
        }

        if (!pu_ubi_parse_volume_size(v->data.mapping, volume, error))
            return FALSE;

        if (!pu_ubi_parse_volume_input(v->data.mapping, prefix, volume, error))
            return FALSE;

        /* Expanding volumes have no size yet and are not checked. */
        if (volume->size > 0) {
            for (GList *i = volume->input; i != NULL; i = i->next) {
                const PuUbiVolumeInput *in = i->data;

                if (in->_size > volume->size) {
                    g_set_error(error, PU_ERROR, PU_ERROR_UBI_PARSE,
                                "Input file '%s' (%" G_GOFFSET_FORMAT " bytes) "
                                "exceeds size of volume '%s' "
                                "(%" G_GINT64_FORMAT " bytes)",
                                in->filename, in->_size, volume->name,
                                volume->size);
                    return FALSE;
                }
            }
        }

        g_debug("Parsed volume: name=%s type=%s filesystem=%s "
                "mkfs-extra-args=%s size=%" G_GINT64_FORMAT " expand=%s",
                volume->name, type_str,
                volume->filesystem ? volume->filesystem : "null",
                volume->mkfs_extra_args, volume->size,
                volume->expand ? "true" : "false");

        parsed = g_list_prepend(parsed, g_steal_pointer(&volume));
    }

    *volumes = g_list_reverse(g_steal_pointer(&parsed));

    return TRUE;
}

gboolean
pu_ubi_find_device(const gchar *sysfs_dir,
                   guint mtd_num,
                   gchar **ubi_node,
                   GError **error)
{
    g_autoptr(GDir) dir = NULL;
    g_autoptr(GError) local_error = NULL;
    const gchar *name;

    g_return_val_if_fail(sysfs_dir != NULL, FALSE);
    g_return_val_if_fail(ubi_node != NULL, FALSE);
    g_return_val_if_fail(*ubi_node == NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    dir = g_dir_open(sysfs_dir, 0, &local_error);
    if (!dir) {
        g_set_error_literal(error, PU_ERROR, PU_ERROR_UBI_DISCOVER,
                            local_error->message);
        g_prefix_error(error, "Failed opening UBI sysfs directory '%s': ",
                       sysfs_dir);
        return FALSE;
    }

    while ((name = g_dir_read_name(dir)) != NULL) {
        g_autofree gchar *filename = NULL;
        gint64 value = 0;

        /* skip UBI volume devices, they are named ubi<major>_<minor> */
        if (!g_str_has_prefix(name, "ubi") || strchr(name, '_'))
            continue;

        filename = g_build_filename(sysfs_dir, name, "mtd_num", NULL);
        if (!pu_file_read_int64(filename, &value, NULL))
            continue;

        if (value == (gint64) mtd_num) {
            *ubi_node = g_strdup_printf("/dev/%s", name);
            return TRUE;
        }
    }

    return TRUE;
}

static gboolean
find_volume_node(const gchar *sysfs_dir,
                 const gchar *ubi_node,
                 const gchar *volume_name,
                 gchar **volume_node,
                 GError **error)
{
    g_autoptr(GDir) dir = NULL;
    g_autoptr(GError) local_error = NULL;
    g_autofree gchar *pattern = NULL;
    g_autofree gchar *basename = NULL;
    const gchar *name;

    g_return_val_if_fail(sysfs_dir != NULL, FALSE);
    g_return_val_if_fail(ubi_node != NULL, FALSE);
    g_return_val_if_fail(volume_name != NULL, FALSE);
    g_return_val_if_fail(volume_node != NULL, FALSE);
    g_return_val_if_fail(*volume_node == NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    dir = g_dir_open(sysfs_dir, 0, &local_error);
    if (!dir) {
        g_set_error_literal(error, PU_ERROR, PU_ERROR_UBI_DISCOVER,
                            local_error->message);
        g_prefix_error(error, "Failed opening UBI sysfs directory '%s': ",
                       sysfs_dir);
        return FALSE;
    }

    basename = g_path_get_basename(ubi_node);
    pattern = g_strdup_printf("%s_", basename);

    while ((name = g_dir_read_name(dir)) != NULL) {
        g_autofree gchar *filename = NULL;
        g_autofree gchar *contents = NULL;

        if (!g_str_has_prefix(name, pattern))
            continue;

        filename = g_build_filename(sysfs_dir, name, "name", NULL);
        if (!g_file_get_contents(filename, &contents, NULL, NULL))
            continue;

        g_strchomp(contents);
        if (g_str_equal(contents, volume_name)) {
            *volume_node = g_strdup_printf("/dev/%s", name);
            return TRUE;
        }
    }

    return TRUE;
}

gboolean
pu_ubi_get_ubi_node(guint mtd_devnum,
                    gchar **ubi_node,
                    GError **error)
{
    return pu_ubi_find_device("/sys/class/ubi", mtd_devnum, ubi_node, error);
}

gboolean
pu_ubi_detach(guint mtd_devnum,
              GError **error)
{
    g_autofree gchar *ubi_node = NULL;
    g_autofree gchar *mtd_num = g_strdup_printf("%u", mtd_devnum);
    const gchar *argv[] = { "ubidetach", "-m", mtd_num, "--", "/dev/ubi_ctrl", NULL };

    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    if (!pu_ubi_find_device("/sys/class/ubi", mtd_devnum, &ubi_node, error))
        return FALSE;

    if (!ubi_node) {
        g_debug("No UBI device attached to MTD %u", mtd_devnum);
        return TRUE;
    }

    g_debug("Detaching UBI device '%s' from MTD %u", ubi_node, mtd_devnum);

    if (!pu_spawn_argv_sync(argv, error)) {
        g_prefix_error(error, "Failed detaching UBI device from MTD %u: ",
                       mtd_devnum);
        return FALSE;
    }

    return TRUE;
}

gboolean
pu_ubi_format(const gchar *mtd_path,
              GError **error)
{
    const gchar *argv[] = { "ubiformat", "-y", "-q", "--", mtd_path, NULL };

    g_return_val_if_fail(mtd_path != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    g_debug("Formatting MTD '%s' with UBI", mtd_path);

    if (!pu_spawn_argv_sync(argv, error)) {
        g_prefix_error(error, "Failed formatting MTD '%s' with UBI: ",
                       mtd_path);
        return FALSE;
    }

    return TRUE;
}

gboolean
pu_ubi_attach(guint mtd_devnum,
              gchar **ubi_node,
              GError **error)
{
    g_autofree gchar *mtd_num = g_strdup_printf("%u", mtd_devnum);
    const gchar *argv[] = { "ubiattach", "-m", mtd_num, "--", "/dev/ubi_ctrl", NULL };

    g_return_val_if_fail(ubi_node != NULL, FALSE);
    g_return_val_if_fail(*ubi_node == NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    g_debug("Attaching MTD %u to UBI", mtd_devnum);

    if (!pu_spawn_argv_sync(argv, error)) {
        g_prefix_error(error, "Failed attaching MTD %u to UBI: ", mtd_devnum);
        return FALSE;
    }

    if (!pu_ubi_find_device("/sys/class/ubi", mtd_devnum, ubi_node, error))
        return FALSE;

    if (*ubi_node == NULL) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT,
                    "Failed finding UBI device of MTD %u", mtd_devnum);
        return FALSE;
    }

    g_debug("MTD %u is now UBI device '%s'", mtd_devnum, *ubi_node);

    return TRUE;
}

gboolean
pu_ubi_get_capacity(const gchar *sysfs_dir,
                    const gchar *ubi_node,
                    gint64 *leb_size,
                    gint64 *eraseblocks_available,
                    GError **error)
{
    g_autofree gchar *basename = NULL;
    g_autofree gchar *leb_size_path = NULL;
    g_autofree gchar *avail_eraseblocks_path = NULL;

    g_return_val_if_fail(sysfs_dir != NULL, FALSE);
    g_return_val_if_fail(ubi_node != NULL, FALSE);
    g_return_val_if_fail(leb_size != NULL, FALSE);
    g_return_val_if_fail(eraseblocks_available != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    basename = g_path_get_basename(ubi_node);

    leb_size_path = g_build_filename(sysfs_dir, basename, "leb_size",
                                     NULL);
    if (!pu_file_read_int64(leb_size_path, leb_size, error)) {
        g_prefix_error(error, "Failed reading LEB size of UBI device '%s': ",
                       ubi_node);
        return FALSE;
    }

    avail_eraseblocks_path = g_build_filename(sysfs_dir, basename,
                                              "avail_eraseblocks", NULL);
    if (!pu_file_read_int64(avail_eraseblocks_path, eraseblocks_available,
                            error)) {
        g_prefix_error(error, "Failed reading available eraseblocks of UBI "
                       "device '%s': ", ubi_node);
        return FALSE;
    }

    if (*leb_size <= 0 || *eraseblocks_available < 0) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT,
                    "Invalid capacity of UBI device '%s': LEB size "
                    "%" G_GINT64_FORMAT ", available eraseblocks "
                    "%" G_GINT64_FORMAT,
                    ubi_node, *leb_size, *eraseblocks_available);
        return FALSE;
    }

    g_debug("UBI device '%s': LEB size=%" G_GINT64_FORMAT " "
            "available eraseblocks=%" G_GINT64_FORMAT,
            ubi_node, *leb_size, *eraseblocks_available);

    return TRUE;
}

static gint64
pu_ubi_bytes_to_lebs(gint64 size,
                    gint64 leb_size)
{
    return size / leb_size + (size % leb_size != 0);
}

static gboolean
pu_ubi_validate_volume_inputs(const PuUbiVolume *volume,
                              gint64 volume_lebs,
                              gint64 leb_size,
                              GError **error)
{
    for (const GList *i = volume->input; i != NULL; i = i->next) {
        const PuUbiVolumeInput *input = i->data;

        /* Files copied or extracted into UBIFS do not map directly to LEBs. */
        if (volume->filesystem && pu_classify_input(input->filename) != PU_INPUT_UBIFS_IMAGE)
            continue;

        if (pu_ubi_bytes_to_lebs(input->_size, leb_size) > volume_lebs) {
            /* Capacity is smaller than the input size, so this cannot overflow. */
            gint64 capacity = volume_lebs * leb_size;

            g_set_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT,
                        "%s '%s' requires %" G_GOFFSET_FORMAT " bytes, but "
                        "volume '%s' has only %" G_GINT64_FORMAT " bytes available",
                        volume->filesystem ? "UBIFS image" : "Raw input",
                        input->filename, input->_size, volume->name, capacity);
            return FALSE;
        }
    }

    return TRUE;
}

gboolean
pu_ubi_plan_volumes(const GList *volumes,
                    gint64 leb_size,
                    gint64 available_lebs,
                    gint64 *expanding_size,
                    GError **error)
{
    gint64 remaining_lebs = available_lebs;
    gint64 expanding_lebs = 0;
    guint num_expanding = 0;

    g_return_val_if_fail(leb_size > 0, FALSE);
    g_return_val_if_fail(available_lebs >= 0, FALSE);
    g_return_val_if_fail(expanding_size != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    *expanding_size = 0;
    for (const GList *v = volumes; v != NULL; v = v->next) {
        const PuUbiVolume *volume = v->data;
        gint64 fixed_lebs;

        if (volume->expand) {
            num_expanding++;
            continue;
        }

        if (volume->size <= 0) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT,
                        "Volume '%s' must have a positive size", volume->name);
            return FALSE;
        }

        /* Match UBI's rounding without overflowing on a large volume size. */
        fixed_lebs = pu_ubi_bytes_to_lebs(volume->size, leb_size);
        if (fixed_lebs > remaining_lebs) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT,
                        "Not enough space for fixed UBI volume '%s': %"
                        G_GINT64_FORMAT " bytes require %" G_GINT64_FORMAT
                        " LEBs, but only %" G_GINT64_FORMAT " LEBs are available "
                        "after accounting for earlier fixed volumes",
                        volume->name, volume->size, fixed_lebs, remaining_lebs);
            return FALSE;
        }
        remaining_lebs -= fixed_lebs;
    }

    if (num_expanding > 0)
        expanding_lebs = remaining_lebs / num_expanding;

    for (const GList *v = volumes; v != NULL; v = v->next) {
        const PuUbiVolume *volume = v->data;
        gint64 volume_lebs;

        if (volume->expand) {
            if (expanding_lebs == 0) {
                g_set_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT,
                            "Not enough space for expanding UBI volume '%s': "
                            "%u LEBs needed (at least one per expanding volume), "
                            "but only %" G_GINT64_FORMAT " LEBs are available "
                            "after reserving fixed volumes",
                            volume->name, num_expanding, remaining_lebs);
                return FALSE;
            }
            if (expanding_lebs > G_MAXINT64 / leb_size) {
                g_set_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT,
                            "Size of expanding UBI volume '%s' (%"
                            G_GINT64_FORMAT " LEBs of %" G_GINT64_FORMAT
                            " bytes each) exceeds the supported byte range",
                            volume->name, expanding_lebs, leb_size);
                return FALSE;
            }
            volume_lebs = expanding_lebs;
        } else {
            volume_lebs = pu_ubi_bytes_to_lebs(volume->size, leb_size);
        }

        if (!pu_ubi_validate_volume_inputs(volume, volume_lebs, leb_size, error))
            return FALSE;
    }

    if (num_expanding > 0) {
        *expanding_size = expanding_lebs * leb_size;
        g_debug("%u expanding UBI volume(s), each of size %" G_GINT64_FORMAT
                " LEBs", num_expanding, expanding_lebs);
    }

    return TRUE;
}

gboolean
pu_ubi_create_volumes(const gchar *ubi_node,
                      GList *volumes,
                      GError **error)
{
    gint64 leb_size = 0;
    gint64 available_lebs = 0;
    gint64 expanding_size = 0;

    g_return_val_if_fail(ubi_node != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    if (volumes == NULL)
        return TRUE;

    /* The attached UBI device already accounts for its own reservations. */
    if (!pu_ubi_get_capacity("/sys/class/ubi", ubi_node, &leb_size,
                             &available_lebs, error))
        return FALSE;

    /* Validate the whole device's volume layout before the first ubimkvol. */
    if (!pu_ubi_plan_volumes(volumes, leb_size, available_lebs, &expanding_size,
                             error)) {
        g_prefix_error(error, "Failed sizing volumes on UBI device '%s': ", ubi_node);
        return FALSE;
    }

    for (GList *v = volumes; v != NULL; v = v->next) {
        const PuUbiVolume *volume = v->data;
        /* Use explicit sizes so creation order (and thus volume IDs) stays
         * independent of which volumes expand. */
        gint64 size = volume->expand ? expanding_size : volume->size;
        g_autofree gchar *size_arg = g_strdup_printf("%" G_GINT64_FORMAT, size);
        const gchar *type = volume->type == PU_UBI_VOLUME_TYPE_STATIC ? "static" : "dynamic";
        const gchar *argv[] = {
            "ubimkvol", "-N", volume->name, "-t", type, "-s", size_arg,
            "--", ubi_node, NULL,
        };

        g_debug("Creating UBI volume '%s'", volume->name);

        if (!pu_spawn_argv_sync(argv, error)) {
            g_prefix_error(error, "Failed creating UBI volume '%s': ",
                           volume->name);
            return FALSE;
        }
    }

    return TRUE;
}

static gboolean
pu_ubi_mkfs_ubifs(const gchar *volume_node,
                  const gchar *extra_args,
                  GError **error)
{
    g_auto(GStrv) extra_argv = NULL;
    g_autoptr(GPtrArray) argv = g_ptr_array_new();

    g_debug("Making filesystem ubifs on UBI volume '%s'", volume_node);

    while (extra_args && g_ascii_isspace(*extra_args))
        extra_args++;
    if (extra_args && *extra_args &&
        !g_shell_parse_argv(extra_args, NULL, &extra_argv, error)) {
        g_prefix_error(error, "Invalid mkfs-extra-args for UBI volume '%s': ",
                       volume_node);
        return FALSE;
    }

    g_ptr_array_add(argv, "mkfs.ubifs");
    for (gchar **arg = extra_argv; arg && *arg; arg++)
        g_ptr_array_add(argv, *arg);
    g_ptr_array_add(argv, "--");
    g_ptr_array_add(argv, (gpointer) volume_node);
    g_ptr_array_add(argv, NULL);

    if (!pu_spawn_argv_sync((const gchar * const *) argv->pdata, error)) {
        g_prefix_error(error, "Failed creating filesystem on UBI volume '%s': ",
                       volume_node);
        return FALSE;
    }

    return TRUE;
}

static gboolean
pu_ubi_update_volume(const gchar *volume_node,
                     const gchar *path,
                     GError **error)
{
    const gchar *argv[] = { "ubiupdatevol", "--", volume_node, path, NULL };

    g_debug("Writing file '%s' to UBI volume '%s'", path, volume_node);

    if (!pu_spawn_argv_sync(argv, error)) {
        g_prefix_error(error, "Failed writing '%s' to UBI volume '%s': ",
                       path, volume_node);
        return FALSE;
    }

    return TRUE;
}

static gboolean
pu_ubi_verify_input(PuUbiVolumeInput *input,
                    const gchar *path,
                    gboolean skip_checksums,
                    GError **error)
{
    if (skip_checksums)
        return TRUE;

    if (!g_str_equal(input->md5sum, "")) {
        g_debug("Checking MD5 sum of input file '%s'", path);
        if (!pu_checksum_verify_file(path, input->md5sum, G_CHECKSUM_MD5, error))
            return FALSE;
    }

    if (!g_str_equal(input->sha256sum, "")) {
        g_debug("Checking SHA256 sum of input file '%s'", path);
        if (!pu_checksum_verify_file(path, input->sha256sum, G_CHECKSUM_SHA256,
                                     error))
            return FALSE;
    }

    return TRUE;
}

static gboolean
pu_ubi_write_volume_data(PuUbiVolume *volume,
                         const gchar *volume_node,
                         const gchar *prefix,
                         gboolean skip_checksums,
                         GError **error)
{
    for (GList *i = volume->input; i != NULL; i = i->next) {
        PuUbiVolumeInput *input = i->data;
        g_autofree gchar *path = NULL;
        g_autofree gchar *output_checksum = NULL;

        path = pu_path_from_filename(input->filename, prefix, error);
        if (!path) {
            g_prefix_error(error, "Failed parsing input filename for UBI volume "
                           "'%s': ", volume->name);
            return FALSE;
        }

        if (!skip_checksums && (guint64) input->_size > G_MAXSIZE) {
            g_set_error(error, PU_ERROR, PU_ERROR_UBI_VERIFY,
                        "Raw input '%s' for volume '%s' is too large for "
                        "read-back verification",
                        input->filename, volume->name);
            return FALSE;
        }

        if (!pu_ubi_verify_input(input, path, skip_checksums, error))
            return FALSE;

        if (!pu_ubi_update_volume(volume_node, path, error))
            return FALSE;

        if (skip_checksums)
            continue;

        output_checksum = pu_checksum_new_from_file(path, 0, G_CHECKSUM_SHA256,
                                                    error);
        if (!output_checksum) {
            g_prefix_error(error, "Failed calculating SHA256 sum of input file '%s': ",
                           input->filename);
            return FALSE;
        }

        g_debug("Verifying SHA256 sum of UBI volume '%s'", volume->name);
        if (!pu_checksum_verify_raw(volume_node, 0, input->_size, output_checksum,
                                    G_CHECKSUM_SHA256, error))
            return FALSE;
    }

    return TRUE;
}

gboolean
pu_ubi_write_volume_filesystem(const PuUbiVolume *volume,
                               const gchar *volume_node,
                               const gchar *prefix,
                               gboolean skip_checksums,
                               const PuUbiFilesystemOps *ops,
                               GError **error)
{
    PuMountSession *session = NULL;
    const PuUbiVolumeInput *first;
    gboolean success = FALSE;

    g_return_val_if_fail(volume != NULL, FALSE);
    g_return_val_if_fail(volume_node != NULL, FALSE);
    g_return_val_if_fail(ops != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    /* A prebuilt image supplies the filesystem that mkfs would create. */
    first = volume->input ? volume->input->data : NULL;
    if ((!first || pu_classify_input(first->filename) != PU_INPUT_UBIFS_IMAGE) &&
        !ops->mkfs(volume_node, volume->mkfs_extra_args, error))
        return FALSE;

    if (!volume->input) {
        g_debug("No input specified. Leaving UBI volume '%s' empty", volume->name);
        return TRUE;
    }

    for (const GList *i = volume->input; i != NULL; i = i->next) {
        PuUbiVolumeInput *input = i->data;
        g_autofree gchar *path = NULL;
        PuInputType type = pu_classify_input(input->filename);
        const gchar *mount_point;

        path = pu_path_from_filename(input->filename, prefix, error);
        if (!path) {
            g_prefix_error(error, "Failed parsing input filename for UBI volume "
                           "'%s': ", volume->name);
            goto cleanup;
        }

        if (!pu_ubi_verify_input(input, path, skip_checksums, error))
            goto cleanup;

        if (type == PU_INPUT_UBIFS_IMAGE) {
            if (session) {
                g_set_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT,
                            "Cannot write UBIFS image '%s' to mounted volume '%s'",
                            input->filename, volume->name);
                goto cleanup;
            }
            if (!ops->update(volume_node, path, error))
                goto cleanup;
        }

        /* Mount writable even for an image-only volume so UBIFS can resize. */
        if (!session) {
            session = ops->mount_open(volume_node, volume->filesystem, NULL, error);
            if (!session)
                goto cleanup;
        }
        if (type == PU_INPUT_UBIFS_IMAGE)
            continue;

        mount_point = ops->mount_path(session);
        if (type == PU_INPUT_ARCHIVE) {
            if (!pu_archive_extract(path, mount_point, error)) {
                g_prefix_error(error, "Failed extracting file '%s' to UBI volume "
                               "'%s': ", input->filename, volume->name);
                goto cleanup;
            }
        } else if (!pu_file_copy(path, mount_point, error)) {
            g_prefix_error(error, "Failed copying file '%s' to UBI volume "
                           "'%s': ", input->filename, volume->name);
            goto cleanup;
        }
    }

    success = TRUE;

cleanup:
    if (session && !ops->mount_close(session, error))
        return FALSE;
    return success;
}

static const PuUbiFilesystemOps filesystem_ops = {
    .mkfs = pu_ubi_mkfs_ubifs,
    .update = pu_ubi_update_volume,
    .mount_open = pu_mount_session_open,
    .mount_path = pu_mount_session_get_path,
    .mount_close = pu_mount_session_close,
};

static gboolean
pu_ubi_write_volume(PuUbiVolume *volume,
                    const gchar *ubi_node,
                    const gchar *prefix,
                    gboolean skip_checksums,
                    GError **error)
{
    g_autofree gchar *volume_node = NULL;

    g_return_val_if_fail(volume != NULL, FALSE);
    g_return_val_if_fail(ubi_node != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    if (!find_volume_node("/sys/class/ubi", ubi_node, volume->name,
                          &volume_node, error))
        return FALSE;

    if (!volume_node) {
        g_set_error(error, PU_ERROR, PU_ERROR_UBI_VERIFY,
                    "Failed finding UBI volume node of volume '%s'", volume->name);
        return FALSE;
    }

    if (volume->filesystem)
        return pu_ubi_write_volume_filesystem(volume, volume_node, prefix,
                                              skip_checksums, &filesystem_ops, error);

    if (!volume->input) {
        g_debug("No input specified. Skipping UBI volume '%s'", volume->name);
        return TRUE;
    }

    return pu_ubi_write_volume_data(volume, volume_node, prefix, skip_checksums,
                                    error);
}

gboolean
pu_ubi_write_volumes(const gchar *ubi_node,
                     GList *volumes,
                     const gchar *prefix,
                     gboolean skip_checksums,
                     GError **error)
{
    g_return_val_if_fail(ubi_node != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    for (GList *v = volumes; v != NULL; v = v->next) {
        if (!pu_ubi_write_volume(v->data, ubi_node, prefix, skip_checksums, error))
            return FALSE;
    }

    return TRUE;
}
