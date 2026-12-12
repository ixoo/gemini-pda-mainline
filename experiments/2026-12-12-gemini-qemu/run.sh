#!/bin/sh
# SPDX-License-Identifier: MIT
# Boots a station boot2 image in the emulated Gemini, unmodified.
# usage: run.sh BOOT_IMAGE [QEMU_ARGS...]
# The serial console is this terminal (Ctrl-A X quits). What the guest touches that is not
# modelled goes to artifacts/qemu/unmodelled.log.
set -eu
[ $# -ge 1 ] || { sed -n 3,6p "$0"; exit 2; }
root=$(cd "$(dirname "$0")/../.." && pwd)
image=$1
shift
exec "$root/artifacts/qemu/build/qemu-system-aarch64" -M gemini-pda -nodefaults \
    -display none -serial mon:stdio -d unimp,guest_errors -D "$root/artifacts/qemu/unmodelled.log" \
    -kernel "$image" "$@"
