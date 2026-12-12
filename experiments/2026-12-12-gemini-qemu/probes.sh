#!/bin/sh
# SPDX-License-Identifier: MIT
# Driver probes that end differently in two kernel logs with initcall_debug: device, driver,
# and the last result in each. usage: probes.sh REAL_DMESG MODEL_DMESG
set -eu
probes() {
    sed -nE 's/.* probe of ([^ ]+) with driver ([^ ]+) returned (-?[0-9]+) .*/\1 \2 \3/p' "$1" |
        awk '{ last[$1 " " $2] = $3 } END { for (p in last) print p, last[p] }' | sort
}
tmp=$(mktemp -d)
trap 'rm -r "$tmp"' EXIT
probes "$1" > "$tmp/real"
probes "$2" > "$tmp/model"
echo "$(comm -12 "$tmp/real" "$tmp/model" | wc -l) probes end the same"
awk 'NR == FNR { m[$1 " " $2] = $3; next }
     { k = $1 " " $2; r[k]; if (!(k in m)) print "only real:  " $0
       else if (m[k] != $3) print "differs:    " k, "real", $3, "model", m[k] }
     END { for (k in m) if (!(k in r)) print "only model: " k, m[k] }' "$tmp/model" "$tmp/real"
