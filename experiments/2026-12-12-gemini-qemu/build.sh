#!/bin/sh
# SPDX-License-Identifier: MIT
# Fetches the pinned upstream QEMU, adds the Gemini machine and builds it, all under the
# ignored artifacts/qemu. Needs git, python3, dtc's libfdt, glib and pixman (Homebrew or
# distribution packages), about 1 GB of disk and, the first time, some ten minutes.
set -eu
tag=v11.1.4
commit=d82d183997549b1c62836a19621dad1cb48fbaf5
here=$(cd "$(dirname "$0")" && pwd)
work=$(cd "$here/../.." && pwd)/artifacts/qemu
mkdir -p "$work/build"

[ -d "$work/src" ] ||
    git clone -q --depth 1 --branch "$tag" https://gitlab.com/qemu-project/qemu.git "$work/src"
[ "$(git -C "$work/src" rev-parse HEAD)" = "$commit" ] || {
    echo "build.sh: $work/src is not QEMU $tag ($commit)" >&2
    exit 1
}
git -C "$work/src" diff --quiet ||
    git -C "$work/src" diff | cmp -s - "$here/qemu/qemu-11.1.4.patch" || {
    echo "build.sh: $work/src has other changes; set them aside first" >&2
    exit 1
}
git -C "$work/src" diff --quiet && git -C "$work/src" apply "$here/qemu/qemu-11.1.4.patch"
ln -sfn "$here/qemu" "$work/src/hw/arm/mt6797"

[ -x "$work/venv/bin/ninja" ] || {
    python3 -m venv "$work/venv"
    "$work/venv/bin/pip" install -q ninja
}
PATH=$work/venv/bin:$PATH
cd "$work/build"
[ -f build.ninja ] || ../src/configure --target-list=aarch64-softmmu --disable-docs \
    --disable-user --disable-tools --disable-guest-agent --disable-werror
exec ninja qemu-system-aarch64
