#!/usr/bin/env bash
set -eo pipefail

probe=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
source "${QNX_SDP:-$HOME/qnx800}/qnxsdp-env.sh"

sdk_include="$QNX_TARGET/usr/include"
sdk_lib="$QNX_TARGET/x86_64/usr/lib"
for file in "$sdk_include/openssl/opensslv.h" "$sdk_include/zlib.h" \
    "$sdk_lib/libcrypto.so.3" "$sdk_lib/libz.a"; do
    if [[ ! -f "$file" ]]; then
        printf 'Missing SDK dependency: %s\n' "$file" >&2
        exit 1
    fi
done

mkdir -p "$HOME/l3-c4"
work=$(mktemp -d "$HOME/l3-c4/build.XXXXXX")
prefix="$work/install"
printf 'Build folder: %s\n' "$work"

git -c advice.detachedHead=false clone --quiet --branch v0.15.0 --depth 1 \
    https://github.com/PJK/libcbor.git "$work/libcbor"
git -c advice.detachedHead=false clone --quiet --branch 1.17.0 --depth 1 \
    https://github.com/Yubico/libfido2.git "$work/libfido2"
printf 'libcbor %s\n' "$(git -C "$work/libcbor" rev-parse HEAD)"
printf 'libfido2 %s\n' "$(git -C "$work/libfido2" rev-parse HEAD)"

for patch in 01-custom-io.patch 02-qnx-compat.patch; do
    git -C "$work/libfido2" apply --whitespace=error "$probe/patches/$patch"
    printf 'Applied %s\n' "$patch"
done

cmake_flags=(-G Ninja -DCMAKE_TOOLCHAIN_FILE="$probe/qnx-x86_64.cmake"
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix"
    -DCMAKE_INSTALL_LIBDIR=lib -DBUILD_SHARED_LIBS=OFF)
cmake -S "$work/libcbor" -B "$work/cbor-build" "${cmake_flags[@]}" \
    -DWITH_EXAMPLES=OFF -DWITH_TESTS=OFF
cmake --build "$work/cbor-build" --parallel 2
cmake --install "$work/cbor-build"

# Give pkg-config only target metadata. The kit ships the libraries without pc files.
mkdir "$work/pkgconfig"
openssl_version=$(sed -n 's/^# define OPENSSL_VERSION_STR "\([^"]*\)".*/\1/p' \
    "$sdk_include/openssl/opensslv.h")
zlib_version=$(sed -n 's/^#define ZLIB_VERSION "\([^"]*\)".*/\1/p' "$sdk_include/zlib.h")
if [[ "$openssl_version" != 3.* || -z "$zlib_version" ]]; then
    printf 'Expected SDK OpenSSL 3 and a zlib version\n' >&2
    exit 1
fi
printf 'SDK OpenSSL %s, zlib %s\n' "$openssl_version" "$zlib_version"
cat > "$work/pkgconfig/libcrypto.pc" <<EOF
Name: libcrypto
Description: SDK OpenSSL crypto library
Version: $openssl_version
Libs: -L$sdk_lib -lcrypto
Cflags: -I$sdk_include
EOF
cat > "$work/pkgconfig/zlib.pc" <<EOF
Name: zlib
Description: SDK compression library
Version: $zlib_version
Libs: -L$sdk_lib -lz
Cflags: -I$sdk_include
EOF
unset PKG_CONFIG_PATH PKG_CONFIG_SYSROOT_DIR
export PKG_CONFIG_LIBDIR="$work/pkgconfig:$prefix/lib/pkgconfig"

cmake -S "$work/libfido2" -B "$work/fido-build" "${cmake_flags[@]}" \
    -DBUILD_STATIC_LIBS=ON -DBUILD_EXAMPLES=OFF -DBUILD_TESTS=OFF \
    -DBUILD_MANPAGES=OFF -DBUILD_TOOLS=OFF
cmake --build "$work/fido-build" --parallel 2
cmake --install "$work/fido-build"

"$QNX_HOST/usr/bin/qcc" -Vgcc_ntox86_64 -I "$prefix/include" "$probe/smoke.c" \
    "$prefix/lib/libfido2.a" "$prefix/lib/libcbor.a" \
    "$sdk_lib/libcrypto.so.3" "$sdk_lib/libz.a" -o "$work/c4-smoke"
wc -c "$prefix/lib/libcbor.a" "$prefix/lib/libfido2.a"
printf 'Guest test: %s\n' "$work/c4-smoke"
