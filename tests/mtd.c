/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2026 PHYTEC Messtechnik GmbH
 */

#include <glib.h>
#include <glib/gstdio.h>
#include "pu-error.h"
#include "pu-mtd.h"
#include "pu-ubi.h"

/* The device path is only needed to construct the object. Parsing a layout
 * configuration never accesses the device itself, so no real MTD device is
 * ever touched by these tests. */
static const gchar *device_path = "/dev/mtd0";

static void
mtd_ubi_success(const gchar *config_file)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(PuConfig) config = NULL;
    g_autoptr(PuMtd) mtd = NULL;

    config = pu_config_new_from_file(config_file, &error);
    g_assert_no_error(error);
    g_assert_nonnull(config);

    mtd = pu_mtd_new(device_path, config, "data", FALSE, &error);
    g_assert_no_error(error);
    g_assert_nonnull(mtd);
}

static void
mtd_ubi(void)
{
    mtd_ubi_success("config/ubi.yaml");
}

static void
mtd_ubi_reuse_name(void)
{
    mtd_ubi_success("config/ubi-reuse-name.yaml");
}

static void
mtd_ubi_fail(const gchar *config_file,
             gint expected_code)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(PuConfig) config = NULL;
    g_autoptr(PuMtd) mtd = NULL;

    config = pu_config_new_from_file(config_file, &error);
    g_assert_no_error(error);
    g_assert_nonnull(config);

    mtd = pu_mtd_new(device_path, config, "data", FALSE, &error);
    g_assert_error(error, PU_ERROR, expected_code);
    g_assert_null(mtd);

    g_clear_error(&error);
}

static void
mtd_ubi_missing_name(void)
{
    mtd_ubi_fail("config/ubi-missing-name.yaml", PU_ERROR_UBI_PARSE);
}

static void
mtd_ubi_missing_size(void)
{
    mtd_ubi_fail("config/ubi-missing-size.yaml", PU_ERROR_UBI_PARSE);
}

static void
mtd_ubi_missing_volumes(void)
{
    mtd_ubi_fail("config/ubi-missing-volumes.yaml", PU_ERROR_UBI_PARSE);
}

static void
mtd_ubi_expand_multiple(void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(PuConfig) config = NULL;
    g_autoptr(PuMtd) mtd = NULL;

    config = pu_config_new_from_file("config/ubi-expand-multiple.yaml", &error);
    g_assert_no_error(error);
    g_assert_nonnull(config);

    mtd = pu_mtd_new(device_path, config, "data", FALSE, &error);
    g_assert_no_error(error);
    g_assert_nonnull(mtd);
}

static void
mtd_ubi_partial_parse(void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(PuConfig) config = NULL;
    g_autoptr(PuMtd) mtd = NULL;
    PuConfigValue *partitions;
    PuConfigValue *partition;
    PuConfigValue *ubi;
    GList *volumes = NULL;

    config = pu_config_new_from_file("config/ubi-partial-parse.yaml", &error);
    g_assert_no_error(error);
    g_assert_nonnull(config);
    partitions = g_hash_table_lookup(pu_config_get_root(config), "partitions");
    partition = partitions->data.sequence->next->data;
    ubi = g_hash_table_lookup(partition->data.mapping, "ubi");

    /* The second volume fails after the first volume and an input were parsed. */
    g_assert_false(pu_ubi_parse_volumes(ubi->data.mapping, "data", &volumes, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_PARSE);
    g_assert_null(volumes);
    g_clear_error(&error);

    mtd = pu_mtd_new(device_path, config, "data", FALSE, &error);
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_PARSE);
    g_assert_null(mtd);
}

static void
mtd_ubi_unknown_type(void)
{
    mtd_ubi_fail("config/ubi-unknown-type.yaml", PU_ERROR_UBI_PARSE);
}

static void
mtd_ubi_unknown_filesystem(void)
{
    mtd_ubi_fail("config/ubi-unknown-filesystem.yaml", PU_ERROR_UBI_PARSE);
}

static void
mtd_ubi_input_too_big(void)
{
    mtd_ubi_fail("config/ubi-input-too-big.yaml", PU_ERROR_UBI_PARSE);
}

static void
mtd_ubi_static_filesystem(void)
{
    mtd_ubi_fail("config/ubi-static-filesystem.yaml", PU_ERROR_UBI_PARSE);
}

static void
mtd_ubi_static_expand(void)
{
    mtd_ubi_fail("config/ubi-static-expand.yaml", PU_ERROR_UBI_PARSE);
}

static void
mtd_ubi_input_and_partition(void)
{
    mtd_ubi_fail("config/ubi-input-and-partition.yaml", PU_ERROR_MTD_PARSE);
}

static void
mtd_ubi_erase_disabled(void)
{
    mtd_ubi_fail("config/ubi-erase-disabled.yaml", PU_ERROR_MTD_PARSE);
}

/* These layouts only need non-empty files; no filesystem image is mounted. */
static void
mtd_ubi_check_volumes(const gchar *volumes,
                      gint expected_code,
                      const gchar *expected_message)
{
    static const gchar *inputs[] = {
        "image.ubifs", "data.txt", "files.tar", "copy.ubifs.backup", "copyxubifs",
    };
    g_autoptr(GError) error = NULL;
    g_autoptr(PuConfig) config = NULL;
    g_autoptr(PuMtd) mtd = NULL;
    g_autofree gchar *dir = g_dir_make_tmp("partup-mtd-XXXXXX", &error);
    g_assert_no_error(error);
    g_assert_nonnull(dir);

    g_autofree gchar *path = g_build_filename(dir, "layout.yaml", NULL);
    g_autofree gchar *layout = g_strconcat("api-version: 5\n"
                                          "partitions:\n"
                                          "  - name: rootfs\n"
                                          "    size: 400MiB\n"
                                          "    ubi:\n"
                                          "      volumes:\n", volumes, NULL);
    g_assert_true(g_file_set_contents(path, layout, -1, &error));
    g_assert_no_error(error);
    for (gsize i = 0; i < G_N_ELEMENTS(inputs); i++) {
        g_autofree gchar *input = g_build_filename(dir, inputs[i], NULL);
        g_assert_true(g_file_set_contents(input, "test", -1, &error));
        g_assert_no_error(error);
    }

    config = pu_config_new_from_file(path, &error);
    if (expected_code == PU_ERROR_CONFIG_PARSING_FAILED) {
        g_assert_null(config);
    } else {
        g_assert_no_error(error);
        g_assert_nonnull(config);
        mtd = pu_mtd_new(device_path, config, dir, FALSE, &error);
    }

    if (expected_message) {
        g_assert_error(error, PU_ERROR, expected_code);
        g_assert_true(g_pattern_match_simple(expected_message, error->message));
        g_assert_null(mtd);
    } else {
        g_assert_no_error(error);
        g_assert_nonnull(mtd);
    }

    for (gsize i = 0; i < G_N_ELEMENTS(inputs); i++) {
        g_autofree gchar *input = g_build_filename(dir, inputs[i], NULL);
        g_assert_cmpint(g_remove(input), ==, 0);
    }
    g_assert_cmpint(g_remove(path), ==, 0);
    g_assert_cmpint(g_rmdir(dir), ==, 0);
}

static void
mtd_ubi_names(void)
{
    mtd_ubi_check_volumes("        - name: ''\n          size: 8MiB\n",
                          PU_ERROR_UBI_PARSE, "*non-empty string name*");
    mtd_ubi_check_volumes("        - name: 42\n          size: 8MiB\n",
                          PU_ERROR_UBI_PARSE, "*non-empty string name*");
    mtd_ubi_check_volumes("        - name: data\n          size: 8MiB\n"
                          "        - name: data\n          size: 8MiB\n",
                          PU_ERROR_UBI_PARSE, "*Duplicate volume name 'data'*");

    /* Both prefixes have 126 bytes, despite having different character counts. */
    g_autofree gchar *ascii = g_strnfill(126, 'a');
    g_autofree gchar *utf8 = g_strnfill(126, ' ');
    for (gsize i = 0; i < 126; i += 2) {
        utf8[i] = '\xc3';
        utf8[i + 1] = '\xa9';
    }

    const gchar *prefixes[] = { ascii, utf8 };
    for (gsize i = 0; i < G_N_ELEMENTS(prefixes); i++) {
        g_autofree gchar *accepted = g_strdup_printf(
                "        - name: '%sx'\n          size: 8MiB\n", prefixes[i]);
        g_autofree gchar *rejected = g_strdup_printf(
                "        - name: '%sxx'\n          size: 8MiB\n", prefixes[i]);
        mtd_ubi_check_volumes(accepted, 0, NULL);
        mtd_ubi_check_volumes(rejected, PU_ERROR_UBI_PARSE, "*exceeds 127 bytes*");
    }
}

static void
mtd_ubi_sizes(void)
{
    static const struct {
        const gchar *size;
        gint code;
        const gchar *message;
    } cases[] = {
        { "1", 0, NULL },
        { "0x10", 0, NULL },
        { "9223372036854775807", 0, NULL },
        { "0", PU_ERROR_UBI_PARSE, "*valid positive size*" },
        { "-1", PU_ERROR_UBI_PARSE, "*valid positive size*" },
        { "bogus", PU_ERROR_UBI_PARSE, "*valid positive size*" },
        { "true", PU_ERROR_UBI_PARSE, "*valid positive size*" },
        { "null", PU_ERROR_UBI_PARSE, "*valid positive size*" },
        { "8796093022208MiB", PU_ERROR_UBI_PARSE, "*valid positive size*" },
        { "9223372036854775808", PU_ERROR_CONFIG_PARSING_FAILED, "*out-of-range integer*" },
        { "0x8000000000000000", PU_ERROR_CONFIG_PARSING_FAILED, "*out-of-range integer*" },
        { "!!int bogus", PU_ERROR_CONFIG_PARSING_FAILED, "*Invalid*integer*" },
    };
    for (gsize i = 0; i < G_N_ELEMENTS(cases); i++) {
        g_autofree gchar *volumes = g_strdup_printf(
                "        - name: data\n          size: %s\n", cases[i].size);
        mtd_ubi_check_volumes(volumes, cases[i].code, cases[i].message);
    }
    mtd_ubi_check_volumes("        - name: data\n          size: 8MiB\n"
                          "          expand: true\n",
                          PU_ERROR_UBI_PARSE, "*both 'size' and 'expand: true'*");
    mtd_ubi_check_volumes("        - name: data\n          size: null\n"
                          "          expand: true\n",
                          PU_ERROR_UBI_PARSE, "*both 'size' and 'expand: true'*");
    mtd_ubi_check_volumes("        - name: data\n          expand: 'true'\n",
                          PU_ERROR_UBI_PARSE, "*'expand'*must be a boolean*");
}

static void
mtd_ubi_raw_inputs(void)
{
    const gchar *raw_types[] = { "type: static", "filesystem: null" };
    for (gsize i = 0; i < G_N_ELEMENTS(raw_types); i++) {
        g_autofree gchar *single = g_strdup_printf(
                "        - name: data\n          size: 8MiB\n          %s\n"
                "          input:\n            - filename: image.ubifs\n",
                raw_types[i]);
        g_autofree gchar *multiple = g_strconcat(single,
                "            - filename: data.txt\n", NULL);
        mtd_ubi_check_volumes(single, 0, NULL);
        mtd_ubi_check_volumes(multiple, PU_ERROR_UBI_PARSE, "*at most one input*");
    }
}

static void
mtd_ubi_filesystem_inputs(void)
{
    const gchar *header = "        - name: data\n          size: 8MiB\n"
                          "          input:\n";
    const gchar *image = "            - filename: image.ubifs\n";
    const gchar *files = "            - filename: data.txt\n"
                         "            - filename: files.tar\n"
                         "            - filename: copy.ubifs.backup\n"
                         "            - filename: copyxubifs\n";
    g_autofree gchar *image_first = g_strconcat(header, image, files, NULL);
    g_autofree gchar *image_last = g_strconcat(header, files, image, NULL);
    g_autofree gchar *two_images = g_strconcat(header, image, image, NULL);
    g_autofree gchar *only_files = g_strconcat(header, files, NULL);

    mtd_ubi_check_volumes(image_first, 0, NULL);
    mtd_ubi_check_volumes(only_files, 0, NULL);
    mtd_ubi_check_volumes(image_last, PU_ERROR_UBI_PARSE,
                          "*'image.ubifs' must be the first input*");
    mtd_ubi_check_volumes(two_images, PU_ERROR_UBI_PARSE,
                          "*'image.ubifs' must be the first input*");
}

static void
mtd_ubi_allocate_single_expander(void)
{
    g_autoptr(GError) error = NULL;
    PuUbiVolume expanding = { .name = "rootfs", .expand = TRUE };
    PuUbiVolume fixed = { .name = "kernel", .size = 1025 };
    GList last = { .data = &fixed };
    GList first = { .data = &expanding, .next = &last };
    gint64 size = 0;

    g_assert_true(pu_ubi_plan_volumes(&first, 1024, 10, &size, &error));
    g_assert_no_error(error);
    g_assert_cmpint(size, ==, 8 * 1024);
}

static void
mtd_ubi_allocate_multiple_expanders(void)
{
    g_autoptr(GError) error = NULL;
    PuUbiVolume rootfs = { .name = "rootfs", .expand = TRUE };
    PuUbiVolume data = { .name = "data", .expand = TRUE };
    PuUbiVolume fixed = { .name = "kernel", .size = 1025 };
    GList last = { .data = &data };
    GList middle = { .data = &fixed, .next = &last };
    GList first = { .data = &rootfs, .next = &middle };
    gint64 size = 0;

    /* Two LEBs for the fixed volume, four per expander, one left unused. */
    g_assert_true(pu_ubi_plan_volumes(&first, 1024, 11, &size, &error));
    g_assert_no_error(error);
    g_assert_cmpint(size, ==, 4 * 1024);
}

static void
mtd_ubi_allocate_insufficient_capacity(void)
{
    g_autoptr(GError) error = NULL;
    PuUbiVolume expanding = { .name = "rootfs", .expand = TRUE };
    PuUbiVolume fixed = { .name = "kernel", .size = 1025 };
    GList last = { .data = &fixed };
    GList first = { .data = &expanding, .next = &last };
    gint64 size = 0;

    g_assert_false(pu_ubi_plan_volumes(&first, 1024, 2, &size, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT);
    g_assert_true(g_pattern_match_simple("*'rootfs'*1 LEBs needed*0 LEBs are available*",
                                         error->message));
    g_clear_error(&error);

    g_assert_false(pu_ubi_plan_volumes(&last, 1024, 1, &size, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT);
    g_assert_true(g_pattern_match_simple("*'kernel'*1025 bytes require 2 LEBs*"
                                         "1 LEBs are available*", error->message));
}

static void
mtd_ubi_allocate_multiple_fixed(void)
{
    g_autoptr(GError) error = NULL;
    PuUbiVolume first_fixed = { .name = "kernel", .size = 1025 };
    PuUbiVolume second_fixed = { .name = "boot", .size = 2049 };
    PuUbiVolume expanding = { .name = "rootfs", .expand = TRUE };
    GList last = { .data = &expanding };
    GList middle = { .data = &second_fixed };
    GList first = { .data = &first_fixed, .next = &middle };
    gint64 size = -1;

    /* The fixed volumes need exactly five LEBs, after rounding separately. */
    g_assert_true(pu_ubi_plan_volumes(&first, 1024, 5, &size, &error));
    g_assert_no_error(error);
    g_assert_cmpint(size, ==, 0);

    middle.next = &last;
    g_assert_true(pu_ubi_plan_volumes(&first, 1024, 6, &size, &error));
    g_assert_no_error(error);
    g_assert_cmpint(size, ==, 1024);
}

static void
mtd_ubi_allocate_too_few_lebs(void)
{
    g_autoptr(GError) error = NULL;
    PuUbiVolume rootfs = { .name = "rootfs", .expand = TRUE };
    PuUbiVolume data = { .name = "data", .expand = TRUE };
    GList last = { .data = &data };
    GList first = { .data = &rootfs, .next = &last };
    gint64 size = -1;

    g_assert_false(pu_ubi_plan_volumes(&first, 1024, 1, &size, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT);
    g_assert_true(g_pattern_match_simple("*'rootfs'*2 LEBs needed*1 LEBs are available*",
                                         error->message));
    g_assert_cmpint(size, ==, 0);
}

static void
mtd_ubi_allocate_overflow(void)
{
    g_autoptr(GError) error = NULL;
    PuUbiVolumeInput image = { .filename = "root.ubifs", ._size = G_MAXINT64 };
    GList inputs = { .data = &image };
    PuUbiVolume volume = {
        .name = "rootfs", .size = G_MAXINT64, .filesystem = "ubifs", .input = &inputs,
    };
    GList volumes = { .data = &volume };
    gint64 size = -1;

    /* A fixed reservation may round past G_MAXINT64 in bytes. Work in LEBs. */
    g_assert_true(pu_ubi_plan_volumes(&volumes, 2, G_MAXINT64 / 2 + 1, &size, &error));
    g_assert_no_error(error);
    g_assert_cmpint(size, ==, 0);

    volume.expand = TRUE;
    volume.input = NULL;
    g_assert_true(pu_ubi_plan_volumes(&volumes, 1, G_MAXINT64, &size, &error));
    g_assert_no_error(error);
    g_assert_cmpint(size, ==, G_MAXINT64);
    g_assert_false(pu_ubi_plan_volumes(&volumes, 2, G_MAXINT64 / 2 + 1, &size, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT);
    g_assert_true(g_pattern_match_simple("*'rootfs'*exceeds the supported byte range*",
                                         error->message));
    g_assert_cmpint(size, ==, 0);
}

static void
mtd_ubi_allocate_check_input(gconstpointer user_data)
{
    gboolean ubifs = GPOINTER_TO_INT(user_data);
    g_autoptr(GError) error = NULL;
    PuUbiVolumeInput input = {
        .filename = ubifs ? "root.ubifs" : "payload.bin", ._size = 2048,
    };
    GList inputs = { .data = &input };
    PuUbiVolume volume = {
        .name = "data", .expand = TRUE, .filesystem = ubifs ? "ubifs" : NULL,
        .input = &inputs,
    };
    PuUbiVolume fixed = { .name = "boot", .size = 1025 };
    GList last = { .data = &volume };
    GList first = { .data = &fixed, .next = &last };
    gint64 size = -1;

    g_assert_true(pu_ubi_plan_volumes(&first, 1024, 4, &size, &error));
    g_assert_no_error(error);
    g_assert_cmpint(size, ==, 2048);

    input._size++;
    g_assert_false(pu_ubi_plan_volumes(&first, 1024, 4, &size, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT);
    g_assert_true(g_str_has_prefix(error->message,
                                  ubifs ? "UBIFS image" : "Raw input"));
    g_assert_nonnull(g_strstr_len(error->message, -1, input.filename));
    g_assert_true(g_pattern_match_simple("*requires 2049 bytes*'data'*2048 bytes available*",
                                         error->message));
    g_assert_cmpint(size, ==, 0);

    /* The allocator also checks fixed volumes against their rounded capacity. */
    g_clear_error(&error);
    volume.expand = FALSE;
    volume.size = 2048;
    g_assert_false(pu_ubi_plan_volumes(&first, 1024, 4, &size, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT);
    g_assert_true(g_pattern_match_simple("*requires 2049 bytes*'data'*2048 bytes available*",
                                         error->message));

    if (ubifs) {
        /* Inputs using the mounted filesystem are not direct writes. */
        g_clear_error(&error);
        input.filename = "root.tar";
        g_assert_true(pu_ubi_plan_volumes(&first, 1024, 4, &size, &error));
        g_assert_no_error(error);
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

    g_test_add_func("/mtd/ubi", mtd_ubi);
    g_test_add_func("/mtd/ubi/missing-name", mtd_ubi_missing_name);
    g_test_add_func("/mtd/ubi/missing-size", mtd_ubi_missing_size);
    g_test_add_func("/mtd/ubi/missing-volumes", mtd_ubi_missing_volumes);
    g_test_add_func("/mtd/ubi/expand-multiple", mtd_ubi_expand_multiple);
    g_test_add_func("/mtd/ubi/allocate/single-expander", mtd_ubi_allocate_single_expander);
    g_test_add_func("/mtd/ubi/allocate/multiple-expanders", mtd_ubi_allocate_multiple_expanders);
    g_test_add_func("/mtd/ubi/allocate/insufficient-capacity",
                    mtd_ubi_allocate_insufficient_capacity);
    g_test_add_func("/mtd/ubi/allocate/multiple-fixed", mtd_ubi_allocate_multiple_fixed);
    g_test_add_func("/mtd/ubi/allocate/too-few-lebs", mtd_ubi_allocate_too_few_lebs);
    g_test_add_func("/mtd/ubi/allocate/overflow", mtd_ubi_allocate_overflow);
    g_test_add_data_func("/mtd/ubi/allocate/raw-input", GINT_TO_POINTER(FALSE),
                         mtd_ubi_allocate_check_input);
    g_test_add_data_func("/mtd/ubi/allocate/ubifs-image", GINT_TO_POINTER(TRUE),
                         mtd_ubi_allocate_check_input);
    g_test_add_func("/mtd/ubi/partial-parse", mtd_ubi_partial_parse);
    g_test_add_func("/mtd/ubi/unknown-type", mtd_ubi_unknown_type);
    g_test_add_func("/mtd/ubi/unknown-filesystem", mtd_ubi_unknown_filesystem);
    g_test_add_func("/mtd/ubi/input-too-big", mtd_ubi_input_too_big);
    g_test_add_func("/mtd/ubi/static-filesystem", mtd_ubi_static_filesystem);
    g_test_add_func("/mtd/ubi/static-expand", mtd_ubi_static_expand);
    g_test_add_func("/mtd/ubi/input-and-partition", mtd_ubi_input_and_partition);
    g_test_add_func("/mtd/ubi/erase-disabled", mtd_ubi_erase_disabled);
    g_test_add_func("/mtd/ubi/reuse-name", mtd_ubi_reuse_name);
    g_test_add_func("/mtd/ubi/names", mtd_ubi_names);
    g_test_add_func("/mtd/ubi/sizes", mtd_ubi_sizes);
    g_test_add_func("/mtd/ubi/raw-inputs", mtd_ubi_raw_inputs);
    g_test_add_func("/mtd/ubi/filesystem-inputs", mtd_ubi_filesystem_inputs);

    return g_test_run();
}
