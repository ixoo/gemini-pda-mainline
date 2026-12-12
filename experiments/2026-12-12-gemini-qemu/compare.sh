#!/bin/sh
# SPDX-License-Identifier: MIT
# Lines of two kernel logs up to the last CPU coming up, without times: "<" only in the
# first, ">" only in the second. usage: compare.sh REAL_DMESG MODEL_DMESG
set -eu
early() {
    sed -E 's/^\[ *[0-9.]+\] //; /^(calling|initcall) /d; / CPU: All CPU/q; /^CPU: All CPU/q' "$1"
}
tmp=$(mktemp -d)
trap 'rm -r "$tmp"' EXIT
early "$1" | sort -u > "$tmp/real"
early "$2" | sort -u > "$tmp/model"
echo "$(comm -12 "$tmp/real" "$tmp/model" | wc -l) lines in both"
comm -23 "$tmp/real" "$tmp/model" | sed 's/^/< /'
comm -13 "$tmp/real" "$tmp/model" | sed 's/^/> /'
