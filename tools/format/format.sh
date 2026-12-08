#!/bin/sh
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright (c) 2026 PHYTEC Messtechnik GmbH
# Author: Martin Schwan <m.schwan@phytec.de>

set -e

UNCRUSTIFY=${UNCRUSTIFY:-uncrustify}
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/../.." && pwd)
CONFIG="$SCRIPT_DIR/uncrustify.cfg"

usage() {
    printf "\
Usage:
  %s check   Check that the C sources match the coding style
  %s fix     Format the C sources in place

The style is described by uncrustify.cfg next to this script. Set the
UNCRUSTIFY variable to use a specific uncrustify binary.\n" \
        "$(basename "$0")" "$(basename "$0")"
}

list_files() {
    cd "$ROOT_DIR"
    git ls-files -- 'src/*.c' 'src/*.h' 'tests/*.c' 'tests/*.h'
}

check() {
    status=0

    for file in $(list_files); do
        if ! "$UNCRUSTIFY" -q -c "$CONFIG" -f "$file" | diff -u "$file" - > /dev/null; then
            printf 'Not formatted: %s\n' "$file"
            status=1
        fi
    done

    if [ "$status" -ne 0 ]; then
        printf '\nRun "%s fix" to format the files above.\n' "$(basename "$0")"
    fi

    return "$status"
}

fix() {
    for file in $(list_files); do
        "$UNCRUSTIFY" --no-backup -q -c "$CONFIG" -f "$file" -o "$file"
    done

    printf 'Formatted %s files.\n' "$(list_files | wc -l)"
}

if [ $# -lt 1 ]; then
    usage
    exit 1
fi

if [ ! -f "$CONFIG" ]; then
    printf 'Error: no config file found at %s\n' "$CONFIG" >&2
    exit 1
fi

if ! command -v "$UNCRUSTIFY" > /dev/null; then
    printf 'Error: uncrustify not found, install it or set UNCRUSTIFY\n' >&2
    exit 1
fi

case "$1" in
    check)
        printf 'Checking C style with %s\n' "$("$UNCRUSTIFY" --version)"
        check
        ;;
    fix)
        printf 'Formatting C sources with %s\n' "$("$UNCRUSTIFY" --version)"
        fix
        ;;
    *)
        usage
        exit 1
        ;;
esac
