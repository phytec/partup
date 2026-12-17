/*
 * SPDX-License-Identifier: GPL-3.0-or-later
 * Copyright (c) 2025 PHYTEC Messtechnik GmbH
 */

#include <errno.h>
#include "pu-unit.h"

typedef struct _PuUnitFactor {
    const gchar *name;
    const gint64 factor;
} PuUnitFactor;
static const PuUnitFactor units[] = {
    { "B", 1LL },
    { "kB", 1000LL },
    { "MB", 1000000LL },
    { "GB", 1000000000LL },
    { "TB", 1000000000000LL },
    { "kiB", 1024LL },
    { "MiB", 1048576LL },
    { "GiB", 1073741824LL },
    { "TiB", 1099511627776LL },
    { NULL, 0 }
};

gint64
pu_unit_get_factor(const gchar *unit)
{
    for (gsize i = 0; units[i].name != NULL; i++) {
        if (!g_ascii_strcasecmp(units[i].name, unit))
            return units[i].factor;
    }

    return -1;
}

gboolean
pu_unit_parse_bytes(const gchar *str, gint64 *bytes)
{
    gchar *end;
    gint64 count;
    gint64 factor;

    g_return_val_if_fail(str != NULL, FALSE);
    g_return_val_if_fail(bytes != NULL, FALSE);

    if (!g_ascii_isdigit(*str))
        return FALSE;

    errno = 0;
    count = g_ascii_strtoll(str, &end, 10);
    if (errno == ERANGE)
        return FALSE;

    factor = *end ? pu_unit_get_factor(end) : 1;
    if (factor <= 0 || count > G_MAXINT64 / factor)
        return FALSE;

    *bytes = count * factor;
    return TRUE;
}
