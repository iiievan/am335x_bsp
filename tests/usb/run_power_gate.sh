#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/../.."
b=$(mktemp -d)
trap 'rm -rf "$b"' EXIT
g++ -std=c++17 -Wall -Wextra -Werror tests/usb/usb_power_gate_test.cpp -o "$b/power"
"$b/power"
echo 'Power gate transitions PASS'
# Also run the existing USB regression suite with deferred DCD connection.
sed -e 's/\r$//' -e 's/^common=(/common=(-DAM335X_USB0_CDC_MSC_REQUIRE_EXTERNAL_POWER=1 /' \
    -e 's@^cd .*@:@' tests/usb/run_dcd_rx_test.sh > "$b/usb.sh"
bash "$b/usb.sh"
