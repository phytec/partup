/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2023 PHYTEC Messtechnik GmbH
 */

#define G_LOG_DOMAIN "partup-emmc"

#include <parted/parted.h>
#include <glib/gstdio.h>
#include "pu-checksum.h"
#include "pu-error.h"
#include "pu-file.h"
#include "pu-hashtable.h"
#include "pu-mount.h"
#include "pu-utils.h"
#include "pu-emmc.h"

#define PARTITION_TABLE_SIZE_MSDOS 1
#define PARTITION_TABLE_SIZE_GPT   34

#define DEFAULT_GRAIN_SIZE         PED_MEBIBYTE_SIZE

typedef struct _PuEmmcInput {
    gchar *filename;
    gchar *md5sum;
    gchar *sha256sum;
    GList *exclude;
    GList *only;

    /* Internal members */
    gsize _size;
} PuEmmcInput;
typedef struct _PuEmmcPartition {
    gchar *label;
    gchar *partuuid;
    PedPartitionType type;
    gchar *filesystem;
    gchar *mkfs_extra_args;
    PedSector size;
    PedSector offset;
    PedSector block_size;
    gboolean expand;
    GList *flags;
    GList *input;
} PuEmmcPartition;
typedef struct _PuEmmcBinary {
    PedSector input_offset;
    PedSector output_offset;
    PuEmmcInput *input;
} PuEmmcBinary;
typedef struct _PuEmmcBootPartitions {
    guint enable;
    gboolean boot_ack;
    GList *input;
} PuEmmcBootPartitions;
typedef struct _PuEmmcControls {
    gchar *hwreset;
    gchar *bootbus;
    PuEmmcBootPartitions *boot_partitions;
} PuEmmcControls;
typedef struct _PuEmmcClean {
    PedSector size;
    PedSector offset;
} PuEmmcClean;

struct _PuEmmc {
    PuFlash parent_instance;

    PedSector expanded_part_size;
    guint num_expanded_parts;
    guint num_logical_parts;

    PedDevice *device;
    PedDisk *disk;

    PedDiskType *disktype;
    PedAlignment *alignment;
    PedConstraint *device_constraint;
    GList *partitions;
    GList *clean;
    GList *raw;
    PuEmmcControls *mmc_controls;
};

G_DEFINE_TYPE(PuEmmc, pu_emmc, PU_TYPE_FLASH)

static gboolean
emmc_create_partition(PuEmmc *self,
                      PuEmmcPartition *part,
                      PedSector start,
                      GError **error)
{
    PedPartition *newpart;
    PedFileSystemType *fstype = NULL;
    PedSector length;
    PedSector end;
    g_autofree PedAlignment *alignment = NULL;
    g_autofree PedConstraint *user_constr = NULL;
    g_autofree PedConstraint *final_constr = NULL;
    g_autofree PedGeometry *range_start = NULL;
    g_autofree PedGeometry *range_end = NULL;

    g_return_val_if_fail(self != NULL, FALSE);
    g_return_val_if_fail(part != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    alignment = ped_alignment_duplicate(self->alignment);
    length = part->size;

    if (g_strcmp0(part->filesystem, "") > 0) {
        fstype = ped_file_system_type_get(part->filesystem);
        if (fstype == NULL) {
            g_set_error(error, PU_ERROR, PU_ERROR_FLASH_LAYOUT,
                        "Failed to recognize filesystem type '%s'",
                        part->filesystem);
            return FALSE;
        }
    }

    if (part->block_size) {
        if (part->block_size % alignment->grain_size) {
            if (alignment->grain_size % part->block_size) {
                g_warning("Block size of partition '%s' at %llds is not a multiple "
                          "of the device's alignment grain size %llds! Ignoring "
                          "specified block size!", part->label, start,
                          alignment->grain_size);
            } else {
                g_debug("Block size of partition '%s' at %llds is smaller and a "
                        "common divisor of the device's alignment grain size %llds. "
                        "Ignoring specified block size.", part->label, start,
                        alignment->grain_size);
            }
        } else {
            ped_alignment_destroy(alignment);
            alignment = ped_alignment_new(0, part->block_size);
        }
    }

    /* EBR needs at least 1 sector in front of a logical partition. */
    if (part->type == PED_PARTITION_LOGICAL) {
        start += alignment->grain_size;
        length -= alignment->grain_size;
        g_debug("logical partition: start=%lld, length=%lld", start, length);
    }

    end = start + length;
    range_start = ped_geometry_new(self->device, start, alignment->grain_size);
    range_end = ped_geometry_new(self->device, end - alignment->grain_size,
                                 alignment->grain_size);

    newpart = ped_partition_new(self->disk, part->type, fstype, start, end);
    if (newpart == NULL) {
        g_set_error(error, PU_ERROR, PU_ERROR_FLASH_LAYOUT,
                    "Failed creating partition");
        return FALSE;
    }

    user_constr = ped_constraint_new(ped_alignment_any, ped_alignment_any,
                                     range_start, range_end, 1, self->device->length);
    if (!user_constr) {
        g_set_error(error, PU_ERROR, PU_ERROR_FLASH_LAYOUT,
                    "Failed creating user constraint");
        return FALSE;
    }

    final_constr = ped_constraint_intersect(user_constr, self->device_constraint);
    if (!final_constr) {
        g_set_error(error, PU_ERROR, PU_ERROR_FLASH_LAYOUT,
                    "Failed calculating final constraint");
        return FALSE;
    }
    g_debug("constraint: (%lld,%lld) - (%lld,%lld) min_size=%lld max_size=%lld",
            final_constr->start_range->start, final_constr->start_range->end,
            final_constr->end_range->start, final_constr->end_range->end,
            final_constr->min_size, final_constr->max_size);

    /* Set PARTLABEL on GPT disks */
    if (ped_disk_type_check_feature(self->disk->type, PED_DISK_TYPE_PARTITION_NAME) &&
                                    part->label) {
        ped_partition_set_name(newpart, part->label);
    }

    for (GList *f = part->flags; f != NULL; f = f->next) {
        if (!ped_partition_set_flag(newpart, GPOINTER_TO_INT(f->data), 1)) {
            g_set_error(error, PU_ERROR, PU_ERROR_FLASH_LAYOUT,
                        "Failed setting partition flag '%s'",
                        ped_partition_flag_get_name(GPOINTER_TO_INT(f->data)));
            return FALSE;
        }
    }

    if (ped_disk_add_partition(self->disk, newpart, final_constr) != 1) {
        g_set_error(error, PU_ERROR, PU_ERROR_FLASH_LAYOUT,
                    "Failed adding partition to disk");
        return FALSE;
    }

    return TRUE;
}

static gboolean
pu_emmc_init_device(PuFlash *flash,
                    GError **error)
{
    PuEmmc *self = PU_EMMC(flash);
    PedDisk *newdisk;

    g_return_val_if_fail(flash != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    if (self->disktype == NULL) {
        g_debug("Nothing to initialize");
        return TRUE;
    }

    g_message("Initializing MMC with new disklabel");

    newdisk = ped_disk_new_fresh(self->device, self->disktype);
    if (newdisk == NULL) {
        g_set_error(error, PU_ERROR, PU_ERROR_FLASH_INIT,
                    "Failed creating new disk");
        return FALSE;
    }

    if (self->disk) {
        ped_disk_destroy(self->disk);
    }
    self->disk = newdisk;
    ped_disk_commit(self->disk);

    return TRUE;
}

static gboolean
pu_emmc_setup_layout(PuFlash *flash,
                     GError **error)
{
    PuEmmc *self = PU_EMMC(flash);
    PedSector part_start = 0;

    g_return_val_if_fail(flash != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    if (self->disktype == NULL) {
        g_debug("No partitions to set up");
        return TRUE;
    }

    g_message("Partitioning MMC");

    for (GList *p = self->partitions; p != NULL; p = p->next) {
        PuEmmcPartition *part = p->data;

        if (part->expand) {
            part->size = self->expanded_part_size;
        }

        g_debug("Creating partition: type=%d filesystem=%s start=%lld size=%lld "
                "offset=%lld block-size=%lld expand=%s",
                part->type, part->filesystem, part_start, part->size,
                part->offset, part->block_size, part->expand ? "true" : "false");

        if (part->type == PED_PARTITION_LOGICAL && !ped_disk_extended_partition(self->disk)) {
            PuEmmcPartition extpart = {0};
            if (!ped_disk_type_check_feature(self->disk->type, PED_DISK_TYPE_EXTENDED)) {
                g_set_error(error, PU_ERROR, PU_ERROR_FLASH_LAYOUT,
                            "Logical partitions are not supported on this disk");
                return FALSE;
            }
            extpart.type = PED_PARTITION_EXTENDED;
            extpart.size = self->device->length - part_start;
            g_debug("Creating extended partition: type=%d start=%lld size=%lld",
                    part->type, part_start, part->size);
            if (!emmc_create_partition(self, &extpart, part_start, error)) {
                return FALSE;
            }
        }

        if (!emmc_create_partition(self, part, part_start + part->offset, error)) {
            return FALSE;
        }
        part_start += part->size + part->offset;
    }

    ped_disk_commit(self->disk);

    if (!pu_wait_for_partitions(error))
        return FALSE;

    return TRUE;
}

static gboolean
pu_emmc_write_data(PuFlash *flash,
                   GError **error)
{
    PuEmmc *self = PU_EMMC(flash);
    guint idx = 0;
    gboolean first_logical_part = FALSE;
    gboolean skip_checksums = FALSE;
    g_autofree gchar *part_path = NULL;
    g_autofree gchar *part_mount = NULL;
    g_autofree gchar *prefix = NULL;

    g_return_val_if_fail(flash != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    g_object_get(flash,
                 "prefix", &prefix,
                 "skip-checksums", &skip_checksums,
                 NULL);

    g_message("Writing data to MMC");

    for (GList *p = self->partitions; p != NULL; p = p->next) {
        PuEmmcPartition *part = p->data;
        if (part->type == PED_PARTITION_LOGICAL && first_logical_part == FALSE) {
            first_logical_part = TRUE;
            idx = 5;
        } else {
            idx++;
        }

        if (g_strcmp0(part->partuuid, "") > 0) {
            if (g_str_equal(self->disktype->name, "gpt")) {
                if (!pu_partition_set_partuuid(self->device->path, idx, part->partuuid, error))
                    return FALSE;
            } else {
                g_warning("Setting PARTUUID is only supported on GPT partitioned devices");
            }
        }

        part_path = pu_device_get_partition_path(self->device->path, idx, error);
        if (part_path == NULL)
            return FALSE;

        g_debug("Creating filesystem '%s' on '%s'", part->filesystem, part_path);

        if (!pu_make_filesystem(part_path, part->filesystem, part->label,
                                part->mkfs_extra_args, error))
            return FALSE;

        if (!part->input) {
            g_debug("No input specified. Skipping '%s'", part_path);
            continue;
        }

        g_debug("Writing to partition '%s'", part_path);

        part_mount = pu_create_mount_point(g_strdup_printf("p%u", idx), error);
        if (part_mount == NULL)
            return FALSE;

        for (GList *i = part->input; i != NULL; i = i->next) {
            PuEmmcInput *input = i->data;
            g_autofree gchar *path = NULL;

            path = pu_path_from_filename(input->filename, prefix, error);
            if (path == NULL) {
                g_prefix_error(error, "Failed parsing input filename for partition: ");
                return FALSE;
            }

            if (!g_str_equal(input->md5sum, "") && !skip_checksums) {
                g_debug("Checking MD5 sum of input file '%s'", path);
                if (!pu_checksum_verify_file(path, input->md5sum,
                                             G_CHECKSUM_MD5, error))
                    return FALSE;
            }
            if (!g_str_equal(input->sha256sum, "") && !skip_checksums) {
                g_debug("Checking SHA256 sum of input file '%s'", path);
                if (!pu_checksum_verify_file(path, input->sha256sum,
                                             G_CHECKSUM_SHA256, error))
                    return FALSE;
            }

            if (g_regex_match_simple(".tar", path, G_REGEX_CASELESS, 0)) {
                if (!pu_mount(part_path, part_mount, NULL, NULL, error))
                    return FALSE;
                if (!pu_archive_extract(path, part_mount, input->exclude,
                                        input->only, error))
                    return FALSE;
                if (!pu_umount(part_mount, error))
                    return FALSE;
            } else if (g_regex_match_simple(".ext[234]$", path, 0, 0) ||
                       pu_is_ext234_image(path)) {
                if (!pu_write_raw(path, part_path, self->device, 0, 0, 0, error))
                    return FALSE;
                if (!pu_resize_filesystem(part_path, error))
                    return FALSE;
                if (!pu_set_ext_label(part_path, part->label, error))
                    return FALSE;
                if (input->exclude || input->only) {
                    if (!pu_mount(part_path, part_mount, NULL, NULL, error))
                        return FALSE;
                    if (!pu_path_remove_exclude_only(part_mount, input->exclude,
                                                     input->only, error))
                        return FALSE;
                    if (!pu_umount(part_mount, error))
                        return FALSE;
                }
            } else if (!part->filesystem) {
                if (!pu_write_raw(path, part_path, self->device, 0, 0, 0, error))
                    return FALSE;
            } else {
                if (!pu_mount(part_path, part_mount, NULL, NULL, error))
                    return FALSE;
                if (!pu_file_copy(path, part_mount, error))
                    return FALSE;
                if (input->exclude || input->only) {
                    if (!pu_path_remove_exclude_only(part_mount, input->exclude,
                                                     input->only, error))
                        return FALSE;
                }
                if (!pu_umount(part_mount, error))
                    return FALSE;
            }
        }
        g_rmdir(part_mount);
    }

    for (GList *c = self->clean; c != NULL; c = c->next) {
        PuEmmcClean *clean = c->data;

        if (clean->size == 0) {
            g_warning("Size 0 specified. Skipping cleaning at %lld", clean->offset);
            continue;
        }

        g_debug("Cleaning at offset %lld with size %lld",
                clean->offset, clean->size);

        if (!pu_write_raw("/dev/zero", self->device->path, self->device, 0,
                          clean->offset, clean->size, error)) {
            return FALSE;
        }
    }

    for (GList *b = self->raw; b != NULL; b = b->next) {
        PuEmmcBinary *bin = b->data;
        PuEmmcInput *input = bin->input;
        g_autofree gchar *path = NULL;
        gsize size = 0;
        g_autofree gchar *output_checksum = NULL;

        path = pu_path_from_filename(input->filename, prefix, error);
        if (path == NULL) {
            g_prefix_error(error, "Failed parsing input filename for binary: ");
            return FALSE;
        }

        if (g_str_equal(path, "")) {
            g_warning("No input specified for binary");
            continue;
        }

        size = pu_file_get_size(path, error);
        if (size == 0) {
            g_prefix_error(error, "Failed retrieving file size for binary: ");
            return FALSE;
        }

        if (!g_str_equal(input->md5sum, "") && !skip_checksums) {
            g_debug("Checking MD5 sum of input file '%s'", path);
            if (!pu_checksum_verify_file(path, input->md5sum,
                                         G_CHECKSUM_MD5, error))
                return FALSE;
        }
        if (!g_str_equal(input->sha256sum, "") && !skip_checksums) {
            g_debug("Checking SHA256 sum of input file '%s'", path);
            if (!pu_checksum_verify_file(path, input->sha256sum,
                                         G_CHECKSUM_SHA256, error))
                return FALSE;
        }

        g_debug("Writing raw data: filename=%s input_offset=%lld output_offset=%lld",
                input->filename, bin->input_offset, bin->output_offset);

        if (!pu_write_raw(path, self->device->path, self->device,
                          bin->input_offset, bin->output_offset, 0, error))
            return FALSE;

        if (!skip_checksums) {
            output_checksum = pu_checksum_new_from_file(path, bin->input_offset *
                                                        self->device->sector_size,
                                                        G_CHECKSUM_SHA256, error);
            g_debug("Verifying SHA256 sum of written output: %s", output_checksum);
            if (!pu_checksum_verify_raw(self->device->path, bin->output_offset *
                                        self->device->sector_size,
                                        size - bin->input_offset *
                                        self->device->sector_size, output_checksum,
                                        G_CHECKSUM_SHA256, error))
                return FALSE;
        }
    }

    if (self->mmc_controls) {
        PuEmmcBootPartitions *boot_partitions = NULL;

        if (pu_has_bootpart(self->device->path)) {
            if (!pu_set_hwreset(self->device->path,
                                   self->mmc_controls->hwreset, error))
                return FALSE;

            if (!pu_set_bootbus(self->device->path,
                                self->mmc_controls->bootbus, error))
                return FALSE;
        }

        boot_partitions = self->mmc_controls->boot_partitions;
        if (boot_partitions && pu_has_bootpart(self->device->path)) {
            GList *input = boot_partitions->input;

            if (!pu_bootpart_enable(self->device->path, boot_partitions->enable,
                                    boot_partitions->boot_ack, error))
                return FALSE;

            for (GList *i = input; i != NULL; i = i->next) {
                PuEmmcBinary *bin = i->data;
                g_autofree gchar *path = NULL;
                gsize size = 0;
                g_autofree gchar *output_checksum = NULL;

                path = pu_path_from_filename(bin->input->filename, prefix, error);
                if (path == NULL) {
                    g_prefix_error(error, "Failed parsing input filename for eMMC boot partition: ");
                    return FALSE;
                }

                if (g_str_equal(path, "")) {
                    g_set_error(error, PU_ERROR, PU_ERROR_FLASH_DATA,
                                "No input specified for eMMC boot partition");
                    return FALSE;
                }

                size = pu_file_get_size(path, error);
                if (size == 0) {
                    g_prefix_error(error, "Failed retrieving file size for binary: ");
                    return FALSE;
                }

                if (!g_str_equal(bin->input->md5sum, "") && !skip_checksums) {
                    g_debug("Checking MD5 sum of input file '%s'", path);
                    if (!pu_checksum_verify_file(path, bin->input->md5sum,
                                                 G_CHECKSUM_MD5, error))
                        return FALSE;
                }
                if (!g_str_equal(bin->input->sha256sum, "") && !skip_checksums) {
                    g_debug("Checking SHA256 sum of input file '%s'", path);
                    if (!pu_checksum_verify_file(path, bin->input->sha256sum,
                                                 G_CHECKSUM_SHA256, error))
                        return FALSE;
                }

                g_debug("Writing eMMC boot partitions: filename=%s input_offset=%lld output_offset=%lld",
                        bin->input->filename, bin->input_offset,
                        bin->output_offset);

                if (!pu_write_raw_bootpart(path, self->device, 0,
                                           bin->input_offset,
                                           bin->output_offset,
                                           error))
                    return FALSE;

                if (!pu_write_raw_bootpart(path, self->device, 1,
                                           bin->input_offset,
                                           bin->output_offset,
                                           error))
                    return FALSE;

                if (!skip_checksums) {
                    output_checksum = pu_checksum_new_from_file(
                            path, bin->input_offset * self->device->sector_size,
                            G_CHECKSUM_SHA256, error);
                    g_debug("Verifying SHA256 sum of written output: %s",
                            output_checksum);
                    if (!pu_checksum_verify_raw_bootpart(self->device->path, 0,
                                                         bin->output_offset *
                                                         self->device->sector_size,
                                                         size - bin->input_offset *
                                                         self->device->sector_size,
                                                         output_checksum,
                                                         G_CHECKSUM_SHA256, error))
                        return FALSE;

                    if (!pu_checksum_verify_raw_bootpart(self->device->path, 1,
                                                         bin->output_offset *
                                                         self->device->sector_size,
                                                         size - bin->input_offset *
                                                         self->device->sector_size,
                                                         output_checksum,
                                                         G_CHECKSUM_SHA256, error))
                        return FALSE;
                }
            }
        }
    }

    g_debug("%s: Finished", G_STRFUNC);

    return TRUE;
}

static void
pu_emmc_class_finalize(GObject *object)
{
    PuEmmc *emmc = PU_EMMC(object);

    for (GList *p = emmc->partitions; p != NULL; p = p->next) {
        PuEmmcPartition *part = p->data;
        g_free(part->label);
        g_free(part->partuuid);
        g_free(part->filesystem);
        g_free(part->mkfs_extra_args);
        g_list_free(g_steal_pointer(&part->flags));
        for (GList *i = part->input; i != NULL; i = i->next) {
            PuEmmcInput *in = i->data;
            g_free(in->filename);
            g_free(in->md5sum);
            g_free(in->sha256sum);
            g_list_free_full(g_steal_pointer(&in->exclude), g_free);
            g_list_free_full(g_steal_pointer(&in->only), g_free);
            g_free(in);
        }
        g_list_free(g_steal_pointer(&part->input));
    }
    g_list_free(g_steal_pointer(&emmc->partitions));

    g_list_free(g_steal_pointer(&emmc->clean));

    for (GList *b = emmc->raw; b != NULL; b = b->next) {
        PuEmmcBinary *bin = b->data;
        g_free(bin->input->filename);
        g_free(bin->input->md5sum);
        g_free(bin->input->sha256sum);
        g_free(bin->input);
        g_free(bin);
    }
    g_list_free(g_steal_pointer(&emmc->raw));

    if (emmc->mmc_controls) {
        g_free(emmc->mmc_controls->hwreset);
        g_free(emmc->mmc_controls->bootbus);
        if (emmc->mmc_controls->boot_partitions) {
            GList *input = emmc->mmc_controls->boot_partitions->input;
            for (GList *b = input; b != NULL; b = b->next) {
                PuEmmcBinary *bin = b->data;
                g_free(bin->input->filename);
                g_free(bin->input->md5sum);
                g_free(bin->input->sha256sum);
                g_free(bin->input);
                g_free(bin);
            }
            g_list_free(g_steal_pointer(&input));
            g_free(emmc->mmc_controls->boot_partitions);
        }
        g_free(emmc->mmc_controls);
    }

    if (emmc->disk)
        ped_disk_destroy(emmc->disk);
    if (emmc->device)
        ped_device_destroy(emmc->device);
    if (emmc->alignment)
        ped_alignment_destroy(emmc->alignment);
    if (emmc->device_constraint)
        ped_constraint_destroy(emmc->device_constraint);

    G_OBJECT_CLASS(pu_emmc_parent_class)->finalize(object);
}

static void
pu_emmc_class_init(PuEmmcClass *class)
{
    PuFlashClass *flash_class = PU_FLASH_CLASS(class);
    GObjectClass *object_class = G_OBJECT_CLASS(class);

    flash_class->init_device = pu_emmc_init_device;
    flash_class->setup_layout = pu_emmc_setup_layout;
    flash_class->write_data = pu_emmc_write_data;

    object_class->finalize = pu_emmc_class_finalize;
}

static void
pu_emmc_init(G_GNUC_UNUSED PuEmmc *self)
{
}

static PedSector
pu_emmc_get_partition_table_size(PuEmmc *emmc)
{
    if (emmc->disktype == NULL)
        return 0;
    else if (g_str_equal(emmc->disktype->name, "msdos"))
        return PARTITION_TABLE_SIZE_MSDOS;
    else if (g_str_equal(emmc->disktype->name, "gpt"))
        return PARTITION_TABLE_SIZE_GPT;

    return 1;
}

static gboolean
pu_emmc_parse_mmc_controls(PuEmmc *emmc,
                           GHashTable *root,
                           GError **error)
{
    PuConfigValue *value_mmc;
    PuConfigValue *value_bootpart;

    g_return_val_if_fail(emmc != NULL, FALSE);
    g_return_val_if_fail(root != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    value_mmc = g_hash_table_lookup(root, "mmc");
    if (!value_mmc) {
        g_debug("No entry 'mmc' found. Skipping...");
        return TRUE;
    }
    if (value_mmc->type != PU_CONFIG_VALUE_TYPE_MAPPING) {
        g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                    "'mmc' is not a valid YAML mapping");
        return FALSE;
    }

    GHashTable *mmc_control = value_mmc->data.mapping;
    emmc->mmc_controls = g_new0(PuEmmcControls, 1);
    emmc->mmc_controls->hwreset=
        pu_hash_table_lookup_string(mmc_control, "hwreset", NULL);
    emmc->mmc_controls->bootbus =
        pu_hash_table_lookup_string(mmc_control, "bootbus", NULL);

    value_bootpart = g_hash_table_lookup(mmc_control, "boot-partitions");
    if (!value_bootpart) {
        g_debug("No entry 'boot-partitions' found. Skipping...");
        return TRUE;
    }
    if (value_bootpart->type != PU_CONFIG_VALUE_TYPE_MAPPING) {
        g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                    "'boot-partitions' is not a valid YAML mapping");
        return FALSE;
    }

    GHashTable *bootpart = value_bootpart->data.mapping;
    emmc->mmc_controls->boot_partitions = g_new0(PuEmmcBootPartitions, 1);
    emmc->mmc_controls->boot_partitions->enable =
        pu_hash_table_lookup_int64(bootpart, "enable", 0);
    emmc->mmc_controls->boot_partitions->boot_ack =
        pu_hash_table_lookup_boolean(bootpart, "boot-ack", FALSE);

    g_debug("Parsed bootpart: enable=%d boot-ack=%s",
            emmc->mmc_controls->boot_partitions->enable,
            emmc->mmc_controls->boot_partitions->boot_ack ? "true" : "false");

    GList *input_list = pu_hash_table_lookup_list(bootpart, "binaries", NULL);
    for (GList *b = input_list; b != NULL; b = b->next) {
        PuConfigValue *v = b->data;
        PuEmmcBinary *bin = g_new0(PuEmmcBinary, 1);
        bin->input_offset = pu_hash_table_lookup_sector(v->data.mapping, emmc->device,
                                                        "input-offset", 0);
        bin->output_offset = pu_hash_table_lookup_sector(v->data.mapping, emmc->device,
                                                         "output-offset", 0);

        PuConfigValue *value_input = g_hash_table_lookup(v->data.mapping, "input");
        if (value_input == NULL) {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "No input specified for boot partition binaries");
            return FALSE;
        }
        if (value_input->type != PU_CONFIG_VALUE_TYPE_MAPPING) {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "'input' of binary does not contain a mapping");
            return FALSE;
        }

        PuEmmcInput *input = g_new0(PuEmmcInput, 1);
        input->filename = pu_hash_table_lookup_string(value_input->data.mapping, "filename", "");
        input->md5sum = pu_hash_table_lookup_string(value_input->data.mapping, "md5sum", "");
        input->sha256sum = pu_hash_table_lookup_string(value_input->data.mapping, "sha256sum", "");

        bin->input = input;
        g_debug("Parsed bootpart input: filename=%s md5sum=%s sha256sum=%s",
                input->filename, input->md5sum, input->sha256sum);

        emmc->mmc_controls->boot_partitions->input =
            g_list_prepend(emmc->mmc_controls->boot_partitions->input, bin);
    }

    emmc->mmc_controls->boot_partitions->input
        = g_list_reverse(emmc->mmc_controls->boot_partitions->input);

    return TRUE;
}

static gboolean
pu_emmc_parse_clean(PuEmmc *emmc,
                    GHashTable *root,
                    GError **error)
{
    PuConfigValue *value_clean = g_hash_table_lookup(root, "clean");
    GList *clean;

    g_return_val_if_fail(emmc != NULL, FALSE);
    g_return_val_if_fail(root != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    if (!value_clean) {
        g_debug("No entry 'clean' found. Skipping...");
        return TRUE;
    }

    if (value_clean->type != PU_CONFIG_VALUE_TYPE_SEQUENCE) {
        g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                    "'clean' is not a sequence");
        return FALSE;
    }
    clean = value_clean->data.sequence;

    for (GList *c = clean; c != NULL; c = c->next) {
        PuConfigValue *v = c->data;
        PuEmmcClean *remove = g_new0(PuEmmcClean, 1);
        remove->offset = pu_hash_table_lookup_sector(v->data.mapping, emmc->device,
                                                     "offset", 0);
        remove->size = pu_hash_table_lookup_sector(v->data.mapping, emmc->device,
                                                   "size", 0);
        emmc->clean = g_list_prepend(emmc->clean, remove);
    }

    emmc->clean = g_list_reverse(emmc->clean);

    return TRUE;
}

static gboolean
pu_emmc_parse_raw(PuEmmc *emmc,
                  GHashTable *root,
                  GError **error)
{
    PuConfigValue *value_raw = g_hash_table_lookup(root, "raw");
    GList *raw;
    g_autofree gchar *path = NULL;
    g_autofree gchar *prefix = NULL;

    g_return_val_if_fail(emmc != NULL, FALSE);
    g_return_val_if_fail(root != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    g_object_get(emmc,
                 "prefix", &prefix,
                 NULL);

    if (!value_raw) {
        g_debug("No entry 'raw' found. Skipping...");
        return TRUE;
    }

    if (value_raw->type != PU_CONFIG_VALUE_TYPE_SEQUENCE) {
        g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                    "'raw' is not a sequence");
        return FALSE;
    }
    raw = value_raw->data.sequence;

    for (GList *b = raw; b != NULL; b = b->next) {
        PuConfigValue *v = b->data;
        PuEmmcBinary *bin = g_new0(PuEmmcBinary, 1);
        bin->input_offset = pu_hash_table_lookup_sector(v->data.mapping, emmc->device,
                                                        "input-offset", 0);
        bin->output_offset = pu_hash_table_lookup_sector(v->data.mapping, emmc->device,
                                                         "output-offset", 0);
        PuConfigValue *value_input = g_hash_table_lookup(v->data.mapping, "input");
        if (value_input == NULL) {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "No input specified for 'raw'");
            return FALSE;
        }
        if (value_input->type != PU_CONFIG_VALUE_TYPE_MAPPING) {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "'input' of binary does not contain a mapping");
            return FALSE;
        }
        PuEmmcInput *input = g_new0(PuEmmcInput, 1);
        input->filename = pu_hash_table_lookup_string(value_input->data.mapping, "filename", "");
        input->md5sum = pu_hash_table_lookup_string(value_input->data.mapping, "md5sum", "");
        input->sha256sum = pu_hash_table_lookup_string(value_input->data.mapping, "sha256sum", "");

        path = pu_path_from_filename(input->filename, prefix, error);
        if (path == NULL)
            return FALSE;

        input->_size = pu_file_get_size(path, error);
        if (!input->_size)
            return FALSE;

        bin->input = input;
        g_debug("Parsed raw input: filename=%s md5sum=%s sha256sum=%s",
                input->filename, input->md5sum, input->sha256sum);

        PedSector min_offset = pu_emmc_get_partition_table_size(emmc);

        if (bin->output_offset < min_offset) {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "Offset of raw binary is too small and would "
                        "overwrite partition table");
            return FALSE;
        }

        emmc->raw = g_list_prepend(emmc->raw, bin);
    }

    emmc->raw = g_list_reverse(emmc->raw);

    return TRUE;
}

static gboolean
pu_emmc_parse_alignment(PuEmmc *emmc,
                        GHashTable *root,
                        GError **error)
{
    g_autofree gchar *alignment = NULL;

    g_return_val_if_fail(emmc != NULL, FALSE);
    g_return_val_if_fail(root != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    alignment = pu_hash_table_lookup_string(root, "alignment", "optimal");

    if (g_str_equal(alignment, "optimum") || g_str_equal(alignment, "optimal")) {
        emmc->alignment = ped_device_get_optimum_alignment(emmc->device);
        if (!emmc->alignment) {
            g_warning("Could not get optimal alignment of device, using %lld bytes",
                      DEFAULT_GRAIN_SIZE);
            emmc->alignment = ped_alignment_new(0, DEFAULT_GRAIN_SIZE / emmc->device->sector_size);
        }
        emmc->device_constraint = ped_device_get_optimal_aligned_constraint(emmc->device);
        if (!emmc->device_constraint) {
            g_set_error(error, PU_ERROR, PU_ERROR_FAILED,
                        "Failed getting optimal aligned constraint");
            return FALSE;
        }
    } else if (g_str_equal(alignment, "minimum") || g_str_equal(alignment, "minimal")) {
        emmc->alignment = ped_device_get_minimum_alignment(emmc->device);
        if (!emmc->alignment) {
            g_warning("Could not get minimal alignment of device, using %lld bytes",
                      DEFAULT_GRAIN_SIZE);
            emmc->alignment = ped_alignment_new(0, DEFAULT_GRAIN_SIZE / emmc->device->sector_size);
        }
        emmc->device_constraint = ped_device_get_minimal_aligned_constraint(emmc->device);
        if (!emmc->device_constraint) {
            g_set_error(error, PU_ERROR, PU_ERROR_FAILED,
                        "Failed getting minimal aligned constraint");
            return FALSE;
        }
    } else {
        g_set_error(error, PU_ERROR, PU_ERROR_FAILED,
                    "Partition alignment type '%s' is not supported", alignment);
        return FALSE;
    }

    return TRUE;
}

static gboolean
pu_emmc_parse_partitions(PuEmmc *emmc,
                         GHashTable *root,
                         GError **error)
{
    PuConfigValue *value_partitions = g_hash_table_lookup(root, "partitions");
    GList *partitions;
    PedSector fixed_parts_size = 0;
    gboolean first_partition = TRUE;

    g_return_val_if_fail(emmc != NULL, FALSE);
    g_return_val_if_fail(root != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    emmc->num_expanded_parts = 0;

    if (!value_partitions) {
        g_debug("No entry 'partitions' found. Skipping...");
        return TRUE;
    }

    if (value_partitions->type != PU_CONFIG_VALUE_TYPE_SEQUENCE) {
        g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                    "'partitions' is not a sequence");
        return FALSE;
    }
    partitions = value_partitions->data.sequence;

    for (GList *p = partitions; p != NULL; p = p->next) {
        PuConfigValue *v = p->data;
        if (v->type != PU_CONFIG_VALUE_TYPE_MAPPING) {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "'partitions' does not contain sequence of mappings");
            return FALSE;
        }

        PuEmmcPartition *part = g_new0(PuEmmcPartition, 1);
        part->label = pu_hash_table_lookup_string(v->data.mapping, "label", NULL);
        part->partuuid = pu_hash_table_lookup_string(v->data.mapping, "partuuid", "");
        part->filesystem = pu_hash_table_lookup_string(v->data.mapping, "filesystem", NULL);
        part->mkfs_extra_args = pu_hash_table_lookup_string(v->data.mapping, "mkfs-extra-args", NULL);
        part->size = pu_hash_table_lookup_sector(v->data.mapping, emmc->device, "size", 0);
        part->offset = pu_hash_table_lookup_sector(v->data.mapping, emmc->device, "offset", 0);
        part->block_size = pu_hash_table_lookup_sector(v->data.mapping, emmc->device, "block-size", 0);
        part->expand = pu_hash_table_lookup_boolean(v->data.mapping, "expand", FALSE);

        g_autofree gchar *type_str = pu_hash_table_lookup_string(v->data.mapping, "type", "primary");
        if (g_str_equal(type_str, "primary")) {
            part->type = PED_PARTITION_NORMAL;
        } else if (g_str_equal(type_str, "logical")) {
            part->type = PED_PARTITION_LOGICAL;
        } else {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "Partition of invalid type '%s' specified", type_str);
            return FALSE;
        }

        if (first_partition) {
            first_partition = FALSE;
            PedSector min_offset = pu_emmc_get_partition_table_size(emmc);

            if (part->offset < min_offset && part->offset > 0) {
                g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                            "Offset of first partition too small and would "
                            "overwrite partition table");
                return FALSE;
            }

            if (part->offset == 0) {
                g_warning("No offset specified for first partition (using "
                          "default of %lld sectors)", min_offset);
                part->offset = min_offset;
            }
        }

        g_debug("Parsed partition: label=%s filesystem=%s mkfs-extra-args=%s "
                "type=%s size=%lld offset=%lld block-size=%lld expand=%s",
                part->label, part->filesystem, part->mkfs_extra_args, type_str,
                part->size, part->offset, part->block_size,
                part->expand ? "true" : "false");

        GList *flag_list = pu_hash_table_lookup_list(v->data.mapping, "flags", NULL);
        if (flag_list != NULL) {
            for (GList *f = flag_list; f != NULL; f = f->next) {
                PuConfigValue *fv = f->data;
                if (fv->type != PU_CONFIG_VALUE_TYPE_STRING) {
                    g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                                "'flags' does not contain a sequence of strings");
                    return FALSE;
                }

                PedPartitionFlag flag = ped_partition_flag_get_by_name(fv->data.string);
                if (!flag) {
                    g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                                "Invalid partition flag '%s'", fv->data.string);
                    continue;
                }
                part->flags = g_list_prepend(part->flags, GINT_TO_POINTER(flag));
            }
            part->flags = g_list_reverse(part->flags);
        }

        GList *input_list = pu_hash_table_lookup_list(v->data.mapping, "input", NULL);
        if (input_list != NULL) {
            for (GList *i = input_list; i != NULL; i = i->next) {
                PuConfigValue *iv = i->data;
                if (iv->type != PU_CONFIG_VALUE_TYPE_MAPPING) {
                    g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                                "'input' does not contain sequence of mappings");
                    return FALSE;
                }

                PuEmmcInput *input = g_new0(PuEmmcInput, 1);
                input->filename = pu_hash_table_lookup_string(iv->data.mapping, "filename", "");
                input->md5sum = pu_hash_table_lookup_string(iv->data.mapping, "md5sum", "");
                input->sha256sum = pu_hash_table_lookup_string(iv->data.mapping, "sha256sum", "");
                GList *exclude_list = pu_hash_table_lookup_list(iv->data.mapping, "exclude", NULL);
                if (exclude_list) {
                    for (GList *e = exclude_list; e; e = e->next) {
                        PuConfigValue *ev = e->data;
                        if (ev->type != PU_CONFIG_VALUE_TYPE_STRING) {
                            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                                        "'exclude' does not contain a sequence of strings");
                            return FALSE;
                        }
                        input->exclude = g_list_append(input->exclude, g_strdup(ev->data.string));
                    }
                }
                GList *only_list = pu_hash_table_lookup_list(iv->data.mapping, "only", NULL);
                if (only_list) {
                    for (GList *o = only_list; o; o = o->next) {
                        PuConfigValue *ov = o->data;
                        if (ov->type != PU_CONFIG_VALUE_TYPE_STRING) {
                            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                                        "'only' does not contain a sequence of strings");
                            return FALSE;
                        }
                        input->only = g_list_append(input->only, g_strdup(ov->data.string));
                    }
                }
                part->input = g_list_prepend(part->input, input);

                g_debug("Parsed partition input: filename=%s md5sum=%s sha256sum=%s",
                        input->filename, input->md5sum, input->sha256sum);
            }
            part->input = g_list_reverse(part->input);
        }

        if (part->size == 0 && !part->expand) {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "Partition with invalid fixed size zero specified");
            return FALSE;
        }
        if (!part->expand && part->size < emmc->alignment->grain_size) {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "Partition '%s' is too small for chosen alignment",
                        part->label);
            return FALSE;
        }

        emmc->partitions = g_list_prepend(emmc->partitions, part);

        fixed_parts_size += part->size + part->offset;
        if (part->expand) {
            emmc->num_expanded_parts++;
        }
        if (part->type == PED_PARTITION_LOGICAL) {
            emmc->num_logical_parts++;
        }
    }

    emmc->partitions = g_list_reverse(emmc->partitions);

    if (emmc->num_expanded_parts > 0) {
        if (emmc->device->length - fixed_parts_size
                < emmc->alignment->grain_size * emmc->num_expanded_parts) {
            g_set_error(error, PU_ERROR, PU_ERROR_EMMC_PARSE,
                        "No space left for expanding partitions");
            return FALSE;
        }
        emmc->expanded_part_size = emmc->device->length - fixed_parts_size
                                   - emmc->alignment->grain_size * emmc->num_logical_parts;

        /* Reserve sectors for secondary GPT */
        if (g_str_equal(emmc->disktype->name, "gpt")) {
            emmc->expanded_part_size -= PARTITION_TABLE_SIZE_GPT;
        }

        emmc->expanded_part_size /= emmc->num_expanded_parts;
        g_debug("%u expanding partitions, each of size %llds",
                emmc->num_expanded_parts, emmc->expanded_part_size);
    }

    return TRUE;
}

static gboolean
pu_emmc_check_raw_overwrite(PuEmmc *emmc,
                            GError **error)
{
    g_return_val_if_fail(emmc != NULL, FALSE);
    g_return_val_if_fail(error == NULL || *error == NULL, FALSE);

    if (emmc->partitions && emmc->raw) {
        PuEmmcPartition *part = emmc->partitions->data;
        gsize part_start = part->offset * emmc->device->sector_size;
        gsize raw_start;
        gsize raw_end;

        for (GList *b = emmc->raw; b != NULL; b = b->next) {
            PuEmmcBinary *bin = b->data;

            raw_start = bin->output_offset * emmc->device->sector_size;
            raw_end = bin->input->_size;
            raw_end += raw_start;
            raw_end -= bin->input_offset * emmc->device->sector_size;

            if (raw_end > part_start) {
                g_set_error(error, PU_ERROR, PU_ERROR_FAILED,
                            "Raw binary overlaps with first partition");
                return FALSE;
            }

            /* Check against all binaries after the current one */
            for (GList *i = b->next; i != NULL; i = i->next) {
                PuEmmcBinary *bin2 = i->data;

                gsize raw2_start = bin2->output_offset * emmc->device->sector_size;
                gsize raw2_end;
                raw2_end = bin2->input->_size;
                raw2_end += raw2_start;
                raw2_end -= bin2->input_offset * emmc->device->sector_size;

                if (!(raw_end < raw2_start || raw_start > raw2_end)) {
                    g_set_error(error, PU_ERROR, PU_ERROR_FAILED,
                                "Raw binary overlaps with other raw binary");
                    return FALSE;
                }
            }
        }
    }

    return TRUE;
}

PuEmmc *
pu_emmc_new(const gchar *device_path,
            PuConfig *config,
            const gchar *prefix,
            gboolean skip_checksums,
            GError **error)
{
    PuEmmc *self;
    GHashTable *root;

    g_return_val_if_fail(device_path != NULL, NULL);
    g_return_val_if_fail(!g_str_equal(device_path, ""), NULL);
    g_return_val_if_fail(config != NULL, NULL);
    g_return_val_if_fail(PU_IS_CONFIG(config), NULL);
    g_return_val_if_fail(error == NULL || *error == NULL, NULL);

    self = g_object_new(PU_TYPE_EMMC,
                        "device-path", device_path,
                        "config", config,
                        "prefix", prefix,
                        "skip-checksums", skip_checksums,
                        NULL);
    root = pu_config_get_root(config);

    self->device = ped_device_get(device_path);
    if (!self->device) {
        g_set_error(error, PU_ERROR, PU_ERROR_FAILED,
                    "Failed getting device '%s'", device_path);
        return NULL;
    }

    ped_unit_set_default(PED_UNIT_SECTOR);

    g_autofree gchar *disklabel = pu_hash_table_lookup_string(root, "disklabel", NULL);
    if (disklabel == NULL) {
        g_debug("No disklabel specified! Skipping partitioning and overwrite checks...");
    } else {
        self->disktype = ped_disk_type_get(disklabel);
        if (!self->disktype) {
            g_set_error(error, PU_ERROR, PU_ERROR_FAILED,
                        "Disklabel '%s' is not supported by libparted", disklabel);
            return NULL;
        }
    }

    if (!pu_emmc_parse_mmc_controls(self, root, error))
        return NULL;
    if (!pu_emmc_parse_raw(self, root, error))
        return NULL;
    if (disklabel && !pu_emmc_parse_alignment(self, root, error))
        return NULL;
    if (disklabel && !pu_emmc_parse_partitions(self, root, error))
        return NULL;
    if (!pu_emmc_parse_clean(self, root, error))
        return NULL;

    if (disklabel && !pu_emmc_check_raw_overwrite(self, error))
        return NULL;

    return g_steal_pointer(&self);
}

PedAlignment *
pu_emmc_get_alignment(PuEmmc *emmc)
{
    return emmc->alignment;
}
