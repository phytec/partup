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
mtd_ubi(void)
{
    g_autoptr(GError) error = NULL;
    g_autoptr(PuConfig) config = NULL;
    g_autoptr(PuMtd) mtd = NULL;

    config = pu_config_new_from_file("config/ubi.yaml", &error);
    g_assert_no_error(error);
    g_assert_nonnull(config);

    mtd = pu_mtd_new(device_path, config, "data", FALSE, &error);
    g_assert_no_error(error);
    g_assert_nonnull(mtd);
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

static void
mtd_ubi_allocate_single_expander(void)
{
    g_autoptr(GError) error = NULL;
    PuUbiVolume expanding = { .name = "rootfs", .expand = TRUE };
    PuUbiVolume fixed = { .name = "kernel", .size = 1025 };
    GList last = { .data = &fixed };
    GList first = { .data = &expanding, .next = &last };
    gint64 size = 0;

    g_assert_true(pu_ubi_calculate_expanding_size(&first, 1024, 10, &size, &error));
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
    g_assert_true(pu_ubi_calculate_expanding_size(&first, 1024, 11, &size, &error));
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

    g_assert_false(pu_ubi_calculate_expanding_size(&first, 1024, 2, &size, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT);
    g_clear_error(&error);

    g_assert_false(pu_ubi_calculate_expanding_size(&last, 1024, 1, &size, &error));
    g_assert_error(error, PU_ERROR, PU_ERROR_UBI_FORMAT);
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
    g_test_add_func("/mtd/ubi/unknown-type", mtd_ubi_unknown_type);
    g_test_add_func("/mtd/ubi/unknown-filesystem", mtd_ubi_unknown_filesystem);
    g_test_add_func("/mtd/ubi/input-too-big", mtd_ubi_input_too_big);
    g_test_add_func("/mtd/ubi/static-filesystem", mtd_ubi_static_filesystem);
    g_test_add_func("/mtd/ubi/static-expand", mtd_ubi_static_expand);
    g_test_add_func("/mtd/ubi/input-and-partition", mtd_ubi_input_and_partition);
    g_test_add_func("/mtd/ubi/erase-disabled", mtd_ubi_erase_disabled);

    return g_test_run();
}
