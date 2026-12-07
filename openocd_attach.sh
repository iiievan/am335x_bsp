#!/usr/bin/env bash
set -eu

usage() {
    printf 'Usage: %s [example]\nDefault example: edma_test\n' "${0##*/}"
}

case "${1-}" in
    -h|--help) usage; exit 0 ;;
esac
if [ "$#" -gt 1 ]; then
    usage >&2
    exit 2
fi

project_dir=$(CDPATH='' cd -- "$(dirname -- "$0")" && pwd)
example=${1:-edma_test}
config="$project_dir/examples/$example/openocd/sd_attach.cfg"
if [ "$example" = ddr_lab ]; then
    config="$project_dir/examples/bootloader/openocd/ddr_lab_attach.cfg"
fi
if [ ! -f "$config" ]; then
    printf 'OpenOCD configuration not found: %s\n' "$config" >&2
    exit 1
fi

case "$(uname -s)" in
    MINGW*|MSYS*) default_openocd=/c/Tools/xpack-openocd-0.12.0-7/bin/openocd.exe ;;
    *) default_openocd=/opt/xpack-openocd-0.12.0-7/bin/openocd ;;
esac
openocd=${AM335X_OPENOCD:-"$default_openocd"}
if [ ! -f "$openocd" ] || [ ! -x "$openocd" ]; then
    printf 'OpenOCD executable not found or not executable: %s\n' "$openocd" >&2
    printf 'Set AM335X_OPENOCD to the full path of the portable executable.\n' >&2
    exit 1
fi

exec "$openocd" -f "$config"
