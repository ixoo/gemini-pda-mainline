#!/bin/bash
# SPDX-License-Identifier: MIT
# Builds Emscripten and the libraries QEMU needs, for the browser, in WORK. The steps and
# versions are those of QEMU's tests/docker/dockerfiles/emsdk-wasm64-cross.docker, with
#  - libffi's address arithmetic fixed for memory above 2 GiB, where it used 32-bit shifts;
#  - glib's libelf and CPU affinity off, which Emscripten does not have.
# usage: build-deps.sh WORK     (Linux, about 3 GB; needs git, curl, a C compiler, autotools)
set -euo pipefail
[ $# -eq 1 ] || { sed -n 3,8p "$0"; exit 2; }
mkdir -p "$1"
cd "$1"
W=$PWD
[ -d emsdk ] || git clone -q https://github.com/emscripten-core/emsdk emsdk
(cd emsdk && ./emsdk install 4.0.10 && ./emsdk activate 4.0.10) >emsdk.log 2>&1
python3 -m venv venv
venv/bin/pip -q install meson==1.5.0 tomli ninja
cat >env.sh <<EOF2
W=$W
source "\$W/emsdk/emsdk_env.sh" >/dev/null 2>&1
export PATH=\$W/venv/bin:\$PATH TARGET=\$W/target CPATH=\$W/target/include
export PKG_CONFIG_PATH=\$W/target/lib/pkgconfig EM_PKG_CONFIG_PATH=\$W/target/lib/pkgconfig
export CFLAGS="-O3 -pthread -DWASM_BIGINT -sMEMORY64=1"
export CXXFLAGS=\$CFLAGS LDFLAGS="-sWASM_BIGINT -sASYNCIFY=1 -L\$W/target/lib -sMEMORY64=1"
EOF2
# shellcheck disable=SC1091
source env.sh
mkdir -p "$TARGET/lib"
list() { for i in $1; do printf "'%s', " "$i"; done | sed 's/, $//'; }
cat >cross.meson <<EOF2
[host_machine]
system = 'emscripten'
cpu_family = 'wasm64'
cpu = 'wasm64'
endian = 'little'
[binaries]
c = 'emcc'
cpp = 'em++'
ar = 'emar'
ranlib = 'emranlib'
pkgconfig = ['pkg-config', '--static']
[built-in options]
c_args = ['-Wno-incompatible-function-pointer-types', $(list "$CFLAGS")]
cpp_args = [$(list "$CFLAGS")]
c_link_args = [$(list "$LDFLAGS")]
cpp_link_args = [$(list "$LDFLAGS")]
EOF2
unpack() { # DIRECTORY URL SHA256
    mkdir -p "$1"
    curl -fsSL "$2" -o "$1.tar"
    echo "$3  $1.tar" | sha256sum -c --quiet
    tar xf "$1.tar" -C "$1" --strip-components=1
}
cross=(--prefix="$TARGET" --cross-file="$W/cross.meson" --default-library=static --buildtype=release)

[ -f "$TARGET/lib/libz.a" ] || {
    unpack zlib https://github.com/madler/zlib/releases/download/v1.3.2/zlib-1.3.2.tar.xz d7a0654783a4da529d1bb793b7ad9c3318020af77667bcae35f95d0e42a792f3
    (cd zlib && emconfigure ./configure --prefix="$TARGET" --static && emmake make install -j"$(nproc)") >zlib.log 2>&1
}
[ -f "$TARGET/lib/libffi.a" ] || {
    unpack libffi https://github.com/libffi/libffi/releases/download/v3.5.2/libffi-3.5.2.tar.gz f3a3082a23b37c293a4fcd1053147b371f2ff91fa7ea1b2a52e335676bac82dc
    sed -i -E '/^#define DEREF_/{s/\(addr >> 1\)/((addr) \/ 2)/;s/\(addr >> 2\)/((addr) \/ 4)/;s/\(addr >> 3\)/((addr) \/ 8)/};/^#define ALIGN_ADDRESS/s/\(addr &= .*/(addr -= (addr) % (align))/' libffi/src/wasm/ffi.c
    (cd libffi && emconfigure ./configure --host=wasm64-unknown-linux --prefix="$TARGET" \
        --enable-static --disable-shared --disable-dependency-tracking --disable-builddir \
        --disable-multi-os-directory --disable-raw-api --disable-docs &&
        emmake make install SUBDIRS=include -j"$(nproc)") >libffi.log 2>&1
}
[ -f "$TARGET/lib/libpixman-1.a" ] || {
    git clone -q --depth 1 -b pixman-0.44.2 https://gitlab.freedesktop.org/pixman/pixman
    (cd pixman && meson setup _build "${cross[@]}" -Dtests=disabled -Ddemos=disabled &&
        meson install -C _build) >pixman.log 2>&1
}
[ -f "$TARGET/lib/libglib-2.0.a" ] || {
    printf '#include <netdb.h>\nint res_query(const char *n, int c, int t, unsigned char *d, int l)\n{ h_errno = HOST_NOT_FOUND; return -1; }\n' >res_query.c
    # shellcheck disable=SC2086
    emcc $CFLAGS -fPIC -c res_query.c -o res_query.o
    emar rcs "$TARGET/lib/libresolv.a" res_query.o
    unpack glib https://download.gnome.org/sources/glib/2.84/glib-2.84.0.tar.xz f8823600cb85425e2815cfad82ea20fdaa538482ab74e7293d58b3f64a5aff6a
    (cd glib && meson setup _build "${cross[@]}" --force-fallback-for=pcre2 -Dlibelf=disabled \
        -Dselinux=disabled -Dxattr=false -Dlibmount=disabled -Dnls=disabled -Dtests=false \
        -Dglib_debug=disabled -Dglib_assert=false -Dglib_checks=false &&
        sed -i -E '/#define HAVE_(POSIX_SPAWN|PTHREAD_GETNAME_NP|PTHREAD_GETAFFINITY_NP) 1/d' _build/config.h &&
        meson install -C _build) >glib.log 2>&1
}
ls "$TARGET"/lib/*.a
