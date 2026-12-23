#!/bin/sh
# Boot an acme-bmc image on QEMU, with the Outlet sensor on I2C bus 3.
#
# usage: run-qemu.sh <image>.static.mtd
#
# Console:  this terminal (Ctrl-a c toggles the QEMU monitor, Ctrl-a x quits)
# SSH:      localhost:2222    HTTPS: localhost:2443
# QMP:      $QMP_SOCKET, used by thermal_test.py
set -eu

if [ $# -ne 1 ]; then
    echo "usage: $0 <image>.static.mtd" >&2
    exit 2
fi

QMP_SOCKET="${QMP_SOCKET:-/tmp/acme-bmc-qmp.sock}"

# Run on a copy: QEMU writes the guest's changes back to the flash file.
flash="$(mktemp --suffix=.mtd)"
trap 'rm -f "$flash"' EXIT
trap 'exit 1' HUP INT TERM
cp --sparse=always "$1" "$flash"

"${QEMU:-qemu-system-arm}" -M ast2600-evb -nographic \
    -drive "file=$flash,format=raw,if=mtd" \
    -net nic \
    -net user,hostfwd=tcp:127.0.0.1:2222-:22,hostfwd=tcp:127.0.0.1:2443-:443 \
    -device tmp105,bus=aspeed.i2c.bus.3,address=0x48,id=outlet \
    -qmp "unix:$QMP_SOCKET,server=on,wait=off"
