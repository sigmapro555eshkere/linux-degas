#!/usr/bin/env bash
# SPDX-License-Identifier: GPL-2.0-only
set -euo pipefail

if [[ $# != 2 ]]; then
    echo "Usage: $0 PREPARED_KERNEL_BUILD OUTPUT_DIRECTORY" >&2
    exit 2
fi

here=$(cd -- "$(dirname -- "$0")" && pwd)
kbuild=$(realpath -- "$1")
out=$(realpath -m -- "$2")
test -s "$kbuild/Module.symvers"
mkdir -p -- "$out"

revision=6bceb1b8e3444dd6caf80ad7470c9e57bbdcd1ab
archive=$out/mediatek-modules-$revision.tar.gz
if [[ ! -f $archive ]]; then
    curl -fL --retry 2 -o "$archive.part" \
        "https://codeload.github.com/mt6897-devs/android_vendor_mediatek_kernel_modules/tar.gz/$revision"
    mv -- "$archive.part" "$archive"
fi
printf '%s  %s\n' 96a281fd192f90e8cd4572723de3b003d0a150e380a27b2ece16abd655cc01f0 "$archive" | sha256sum --check

source_tree=$(mktemp -d)
trap 'rm -rf -- "$source_tree"' EXIT
tar -xzf "$archive" -C "$source_tree" --strip-components=1 --wildcards '*/connectivity/gps'
patch -d "$source_tree" -p1 < "$here/0001-port-v051-to-mainline.patch"

module=$source_tree/connectivity/gps/data_link/plat/v051
# Keep the temporary extraction path out of DWARF and the module build ID.
make -C "$kbuild" ARCH=arm64 LLVM=1 M="$module" CONFIG_MTK_GPS_SUPPORT=y \
    KCFLAGS="${KCFLAGS:-} -fdebug-prefix-map=$source_tree=." modules
install -m 0644 "$module/gps_drv_dl_v051.ko" "$out/gps_drv_dl_v051.ko"
sha256sum "$out/gps_drv_dl_v051.ko"
