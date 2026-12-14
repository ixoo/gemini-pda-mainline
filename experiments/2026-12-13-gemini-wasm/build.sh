#!/bin/bash
# SPDX-License-Identifier: MIT
# Builds the Gemini model for the browser in WORK, after build-deps.sh WORK.
# usage: build.sh WORK [interpreter]
# By default with the WebAssembly code generator of
# https://patchew.org/QEMU/cover.1769407033.git.ktokunaga.mail@gmail.com (v4, not in QEMU
# 11.1.4 nor 11.2.0-rc4); "interpreter" builds what QEMU 11.1.4 has, about six times slower.
# Leaves WORK/b-{jit,tci}/qemu-system-aarch64.{js,wasm}.
set -euo pipefail
[ $# -ge 1 ] || { sed -n 3,9p "$0"; exit 2; }
here=$(cd "$(dirname "$0")" && pwd)
model_commit=6ad888532f010e2f61ec488e8a804a8388b077f0  # of gemini-pda-qemu
series=0c1260ac95       # the tag's commit
kind=jit
options=()
[ "${2:-}" != interpreter ] || { kind=tci; options=(--enable-tcg-interpreter); }
cd "$1"
[ -d gemini-pda-qemu ] || git clone -q https://github.com/ixoo/gemini-pda-qemu.git
git -C gemini-pda-qemu checkout -q "$model_commit"
model=$PWD/gemini-pda-qemu/qemu
# shellcheck disable=SC1091
source env.sh
src=$PWD/qemu-$kind
[ -d "$src" ] || {
    git clone -q -b v11.1.4 --single-branch https://gitlab.com/qemu-project/qemu.git "$src"
    cd "$src"
    [ "$(git rev-parse HEAD)" = d82d183997549b1c62836a19621dad1cb48fbaf5 ]
    if [ $kind = jit ]; then
        git config user.name build
        git config user.email build@localhost
        git fetch -q https://github.com/patchew-project/qemu \
            tags/patchew/cover.1769407033.git.ktokunaga.mail@gmail.com
        [[ $(git rev-parse FETCH_HEAD) = "$series"* ]]
        # 11.1.4 no longer has the MIPS host, so drop the series' changes to it.
        git cherry-pick "$(git merge-base HEAD FETCH_HEAD)..FETCH_HEAD" >/dev/null 2>&1 || while [ -d .git/sequencer ]; do
            if git status --short | grep -E '^(DU|UD|UU|AA) ' | grep -qv mips64; then exit 1; fi
            git rm -q --cached tcg/mips64/tcg-target.c.inc 2>/dev/null || true
            rm -rf tcg/mips64
            GIT_EDITOR=true git cherry-pick --continue >/dev/null 2>&1 ||
                git cherry-pick --skip >/dev/null 2>&1 || true
        done
    fi
    git apply "$model/qemu-11.1.4.patch"
    # The GPU model's half floats, and 3 GiB of memory, as the guest needs 2.
    sed -i "s/^c_args = \['-pthread'/&,'-D_Float16=__fp16'/;s/TOTAL_MEMORY=2GB/TOTAL_MEMORY=3GB/g;s/TTY,FS'/TTY,FS,HEAPU8'/g" configs/meson/emscripten.txt
    echo "system_ss.add(files('page.c'))" >>ui/meson.build
    cd - >/dev/null
}
# The loader's 30 s watchdog would restart the machine before a kernel this slow takes it over.
rm -rf "$src/hw/arm/mt6797"
cp -R "$model" "$src/hw/arm/mt6797"
sed -i '/the watchdog expired/,/qemu_system_reset_request/d' "$src/hw/arm/mt6797/soc.c"
ln -sfn "$here/page.c" "$src/ui/page.c"
mkdir -p "b-$kind"
cd "b-$kind"
[ -f build.ninja ] || emconfigure "$src/configure" --static --cpu=wasm64 \
    --target-list=aarch64-softmmu --without-default-features --enable-system --enable-tcg \
    --enable-fdt=internal --disable-werror "${options[@]}" >configure.log 2>&1
ninja qemu-system-aarch64.js >make.log 2>&1 || { grep -E "FAILED|error:" make.log | cut -c1-200; exit 1; }
ls -l qemu-system-aarch64.js qemu-system-aarch64.wasm
