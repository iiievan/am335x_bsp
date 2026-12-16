#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
build="$(mktemp -d)"
trap 'rm -rf "$build"' EXIT
for opt in -O0 -Os; do
    g++ -std=c++17 "$opt" -Wall -Wextra -Werror \
        -DCFG_TUSB_OS=OPT_OS_NONE -DLOG_COMPILED_LEVEL=3 \
        -Isrc -Iexamples/usb0_cdc_msc/src -Ithirdparty/tinyusb/src \
        tests/usb/tusb_dcd_rx_test.cpp src/hal/USB/tusb_dcd_am335x.cpp \
        src/hal/USB/FifoAllocator.cpp src/hal/USB/UsbIrq.cpp \
        -o "$build/dcd_rx_test"
    "$build/dcd_rx_test"
done
for size in 512 4096; do
    gcc -std=c11 -Os -Wall -Wextra -Werror -DCFG_TUSB_OS=OPT_OS_NONE \
        -DAM335X_USB0_MSC_BUFFER_SIZE="$size" \
        -Iexamples/usb0_cdc_msc/src -Ithirdparty/tinyusb/src \
        tests/usb/tusb_msc_write_test.c thirdparty/tinyusb/src/class/msc/msc_device.c \
        -o "$build/msc_write_test"
    "$build/msc_write_test"
done
# Existing control/CDC regression test with the real TinyUSB core.
common=(-DCFG_TUSB_OS=OPT_OS_NONE -DLOG_COMPILED_LEVEL=4
    -DAM335X_DCD_CLOCK_CHECK=1 -DAM335X_USB_CLOCK_TEST=1
    -Isrc -Iexamples/usb0_cdc_console/src -Ithirdparty/tinyusb/src)
objects=()
for source in thirdparty/tinyusb/src/tusb.c \
    thirdparty/tinyusb/src/common/tusb_fifo.c \
    thirdparty/tinyusb/src/device/usbd.c \
    thirdparty/tinyusb/src/class/cdc/cdc_device.c \
    examples/usb0_cdc_console/src/usb_descriptors.c; do
    object="$build/$(basename "$source").o"
    gcc -std=c11 -Os "${common[@]}" -c "$source" -o "$object"
    objects+=("$object")
done
g++ -std=c++17 -Os "${common[@]}" tests/usb/tusb_dcd_test.cpp \
    src/hal/USB/tusb_dcd_am335x.cpp src/hal/USB/FifoAllocator.cpp src/hal/USB/UsbIrq.cpp \
    "${objects[@]}" -o "$build/dcd_regression"
"$build/dcd_regression"

# Run EP1 with production defaults as well as the recorder.
for trace in 0 1; do
    echo "MSC EP1 trace=$trace"
    g++ -std=c++17 -Os -Wall -Wextra -Werror \
        -DCFG_TUSB_OS=OPT_OS_NONE -DLOG_COMPILED_LEVEL=3 \
        -DAM335X_MSC_TRACE="$trace" -Isrc -Iexamples/usb0_msc_sd/src -Ithirdparty/tinyusb/src \
        tests/usb/tusb_dcd_rx_test.cpp src/hal/USB/tusb_dcd_am335x.cpp \
        src/hal/USB/FifoAllocator.cpp src/hal/USB/UsbIrq.cpp \
        examples/usb0_msc_sd/src/MscTrace.cpp -o "$build/msc_ep1_trace"
    "$build/msc_ep1_trace"
done

# Check both instrumented C layers with the MSC-only configuration.
gcc -std=c11 -Os -Wall -Wextra -Werror -DCFG_TUSB_OS=OPT_OS_NONE \
    -DAM335X_MSC_TRACE=1 -Iexamples/usb0_msc_sd/src -Ithirdparty/tinyusb/src -fsyntax-only \
    thirdparty/tinyusb/src/device/usbd.c thirdparty/tinyusb/src/class/msc/msc_device.c

for size in 512 4096; do
    gcc -std=c11 -Os -Wall -Wextra -Werror -DCFG_TUSB_OS=OPT_OS_NONE \
        -DAM335X_USB0_MSC_BUFFER_SIZE="$size" \
        -DAM335X_MSC_TRACE=1 -Iexamples/usb0_msc_sd/src -Ithirdparty/tinyusb/src \
        tests/usb/tusb_msc_write_test.c thirdparty/tinyusb/src/class/msc/msc_device.c \
        -o "$build/msc_ep1_class_trace"
    "$build/msc_ep1_class_trace"
done
