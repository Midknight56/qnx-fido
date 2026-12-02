#!/usr/bin/env bash
# Copyright 2026 Adrian Ferguson
# SPDX-License-Identifier: Apache-2.0
PATH="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)/tools:$PATH"; export PATH  # repo copy of qvm first
set -eo pipefail
package=$(cd "$(dirname "$0")" && pwd -P)
repo=$(cd "$package/../.." && pwd -P)
if [[ -z ${QNX_TARGET:-} ]]; then
    source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"
fi
set -u

external_dir() {
    local dir ancestor
    dir=$(realpath -m "$1")
    ancestor=$dir
    while [[ $ancestor != / ]]; do
        if [[ -e $ancestor/.git ]]; then
            printf 'Use a build folder outside the checkout: %s\n' "$dir" >&2
            return 2
        fi
        ancestor=$(dirname "$ancestor")
    done
    printf '%s\n' "$dir"
}

build_root=$(external_dir "${1:-$HOME/.cache/keygate/7-E}")
prefix=$(external_dir "$build_root/install")
upstream=$(external_dir "$build_root/upstream")
mkdir -p "$build_root"
exec 9>"$build_root/build.lock"
flock 9
bash "$repo/scripts/fetch-upstream.sh" "$upstream"

work=$(mktemp -d "$build_root/build.XXXXXX")
trap 'rm -rf -- "$work"' EXIT
trap 'exit 130' INT
trap 'exit 143' TERM
for library in libcbor libfido2; do
    mkdir "$work/$library"
    git -C "$upstream/$library" archive HEAD | tar -x -C "$work/$library"
done
for patch in 01-qnx-transport.patch 02-qnx-compat.patch; do
    (cd "$work/libfido2" && git apply --whitespace=error "$repo/patches/$patch")
done
cp "$package/hid_qnx.c" "$repo/include/fido_dev.h" "$work/libfido2/src/"

sdk_include="$QNX_TARGET/usr/include"
sdk_lib="$QNX_TARGET/x86_64/usr/lib"
openssl_version=$(sed -n 's/^# define OPENSSL_VERSION_STR "\([^"]*\)".*/\1/p' \
    "$sdk_include/openssl/opensslv.h")
zlib_version=$(sed -n 's/^#define ZLIB_VERSION "\([^"]*\)".*/\1/p' "$sdk_include/zlib.h")
if [[ $openssl_version != 3.* || -z $zlib_version ||
      ! -f $sdk_lib/libcrypto.so.3 || ! -f $sdk_lib/libz.a ]]; then
    echo "Need the kit OpenSSL 3 and zlib libraries" >&2
    exit 1
fi

mkdir "$work/pkgconfig"
cat > "$work/pkgconfig/libcrypto.pc" <<EOF
Name: libcrypto
Description: Kit OpenSSL crypto library
Version: $openssl_version
Libs: -L$sdk_lib -lcrypto
Cflags: -I$sdk_include
EOF
cat > "$work/pkgconfig/zlib.pc" <<EOF
Name: zlib
Description: Kit compression library
Version: $zlib_version
Libs: -L$sdk_lib -lz
Cflags: -I$sdk_include
EOF
unset PKG_CONFIG_PATH PKG_CONFIG_SYSROOT_DIR
export PKG_CONFIG_LIBDIR="$work/pkgconfig:$prefix/lib/pkgconfig"

cmake_flags=(-G Ninja "-DCMAKE_TOOLCHAIN_FILE=$package/qnx-x86_64.cmake"
    -DCMAKE_BUILD_TYPE=Release "-DCMAKE_INSTALL_PREFIX=$prefix"
    -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF)
cmake -S "$work/libcbor" -B "$work/cbor-build" "${cmake_flags[@]}" \
    -DWITH_EXAMPLES=OFF -DWITH_TESTS=OFF
cmake --build "$work/cbor-build" --parallel 2
cmake --install "$work/cbor-build"

cmake -S "$work/libfido2" -B "$work/fido-build" "${cmake_flags[@]}" \
    -DBUILD_STATIC_LIBS=ON -DBUILD_EXAMPLES=OFF -DBUILD_TESTS=OFF \
    -DBUILD_MANPAGES=OFF -DBUILD_TOOLS=OFF
cmake --build "$work/fido-build" --parallel 2
cmake --install "$work/fido-build"

mkdir -p "$prefix/bin"
qcc -Vgcc_ntox86_64 -std=gnu11 -Wall -Wextra -Werror -I "$repo/include" -I "$prefix/include" \
    "$package/info.c" "$prefix/lib/libfido2.a" "$prefix/lib/libcbor.a" \
    "$sdk_lib/libcrypto.so.3" "$sdk_lib/libz.a" -o "$prefix/bin/keygate-info"
wc -c "$prefix/lib/libcbor.a" "$prefix/lib/libfido2.a"
printf 'Guest info program: %s\n' "$prefix/bin/keygate-info"
